# Design: fix-webgpu-completion-semantics

## Context

The RHI seam promises three ways to observe completion: a blocking wait (`WaitForFence(handle, timeout)`), an immediate poll (`timeout == 0`), and a completion callback (`Submission::on_complete`). Vulkan honors all three natively (`vkQueueSubmit` signals exactly the fence it is handed; `vkWaitForFences`/`vkGetFenceStatus` read it). The WebGPU backend does not: `Fence::GetHandle()` returns an invalid handle, `Submit` and `WaitForFence` both ignore their fence parameter, and every wait degrades to "has the entire queue drained?" via a work-done callback registered lazily at wait time and then spun on (`wgpuInstanceProcessEvents` + `emscripten_sleep(0)` under a 2 ms budget for polls).

On the browser this conflation has two visible consequences. The render frame slots (three, per `FrameManager`'s `FRAMES_IN_FLIGHT`) can never be reported free while any physics work is queued, so `TryStartFrame` returns `k_frame_busy` and frames are dropped. And `PhysicsApp::Step` — which submits one physics batch per call without waiting on the browser (its `WaitForFence(handle, 0)` poll gives up) — keeps the single ordered queue growing without bound, so the queue never drains and the rigid body page stops presenting until paused. Two `__EMSCRIPTEN__` forks in `PhysicsApp::Step` exist only to compensate for the untrustworthy wait, and the epoch tracker receives completion reports for submissions whose completion was never observed.

The key realization: `wgpuQueueOnSubmittedWorkDone` registered **at submit time** answers "is the work up to and including this submission complete?" — which on an ordered queue is exactly the per-submission semantics a Vulkan fence has. The callback vehicle already exists for `on_complete`; the fix is to make it the backend's always-on bookkeeping instead of a lazily-registered, spin-awaited exception.

## Goals / Non-Goals

**Goals:**

- Per-fence completion semantics on the WebGPU backend, matching Vulkan: a fence answers "did *this* submission complete", not "is the queue empty".
- `WaitForFence(handle, 0)` is a pure flag read — no event pumping, no sleep, no callback registration — cheap enough to call every frame.
- `PhysicsApp::Step` keeps its synchronous host contract (Python RL loops, actuators, eleven desktop tests unchanged); the browser implements "block" as a cooperative asyncify wait with no give-up budget.
- The browser's per-step physics queue depth is bounded to one outstanding submission, which removes the frame-drop/starvation feedback loop.
- Delete the `PhysicsApp` `__EMSCRIPTEN__` forks; examples drive frames through `emscripten_set_main_loop`; the duplicated browser data-root blocks converge into one utility.

**Non-Goals:**

- `MainClass::MainLoop` browserization — no browser consumer exists today.
- Removing init-time spins (adapter/device requests in `PumpUntil`, screenshot capture readback) — one-shot paths outside the frame loop, acceptable as-is.
- Fixing the browser `WaitForIdle` shortcircuit — harmless by construction: the ordered queue makes the GPU-side read-before-write ordering automatic, and staging uploads on this backend are submit-time-synchronous queue writes, so no CPU-side staging hazard exists. Recorded as a known lie, not touched.
- Any change to the Vulkan backend, the epoch tracker's protocol, or the seam's `ObjectHandle` type.

## Decisions

### D1: The fence handle wraps the fence state pointer

`Fence::GetHandle()` flattens the address of the fence's `impl` state into the existing `ObjectHandle<FenceHandleTag>`, following the same pattern as `FromWgpu`/`ToWgpu`. The state gains one field, `last_submission_id`.

- *Why over a backend registry keyed by id:* the handle's validity then equals the `Fence` object's lifetime — the same property a Vulkan fence handle has — with zero lookup tables and zero registry lifetime management. No consumer needs a handle that outlives its fence.
- Semantics mirror Vulkan exactly: an unstamped fence (created, never submitted-with) reports complete, matching a fence created signaled; `Reset()` stamps a "nothing tracks me" sentinel so the window between reset and the next submit reads not-complete, matching `vkResetFences`.

### D2: The completion ledger is two integers registered at submit time

The device context keeps `next_submission_id` (increments on every real submit) and `last_completed_id` (advanced only by work-done callbacks). Every `wgpuQueueSubmit` registers a work-done callback that sets `last_completed_id = submitted_id`; the callback also invokes `submission.on_complete` when present. `Submit` stamps the caller's fence with the submission id. An empty submission (all command buffers invalid) neither increments the counter nor registers a callback — there is no queue work to observe.

- *Why per-submit registration is acceptable overhead:* roughly two registrations per frame (one render batch, one physics step). The existing `on_complete` path already registers exactly this callback when a submission carries one, so the render path's callback count is unchanged.
- *Why the old `submissions_since_completion` counter retires:* it could only answer the queue-wide question; the ledger answers both the per-fence question and (as `last_completed_id == next_submission_id - 1`) the idle question the old counter was approximating. Its idle-queue special case ("a work-done callback on an idle queue has been seen not to fire") disappears with it, because registration now always follows a real submit.

### D3: `WaitForFence` splits by timeout, per platform

- Poll (`timeout == 0`): return `fence.stamp <= last_completed_id`. Two integer reads; the browser equivalent of `vkGetFenceStatus`.
- Browser true wait (`timeout > 0`): loop `wgpuInstanceProcessEvents` + `emscripten_sleep(0)` until the flag flips — **no budget, no give-up**. Asyncify suspends the C++ stack each round; the completion callback is delivered as a microtask between rounds and resumes the waiter. This is cooperative blocking: the event loop keeps running, which is what distinguishes it from the forbidden native blocking wait.
- Native desktop WebGPU: the existing `wgpuInstanceWaitAny` path is untouched.

*Alternative considered and rejected:* converting `Step` to a try-step API (return busy, retry next tick). It would also bound the queue, but it breaks `Step`'s synchronous host contract — every consumer (Python RL loops, actuators, eleven desktop tests) is written against "when `Step` returns, the state is settled". The browser is capable of honoring that contract cooperatively, so the contract stays.

### D4: Frame slots stay skip-not-wait; physics becomes wait-not-skip

The render path keeps its current shape: `TryStartFrame` polls the slot fence and skips the frame on busy — per-fence flags now make that poll cheap *and* accurate (a slot is free the moment its own submission completed, regardless of physics depth). The physics path waits inside `Step` on the browser, so when `Step` returns the queue is drained and the subsequent `RenderNextFrame` virtually never finds a busy slot. The freeze's feedback loop (busy slot → skip render → keep stepping → queue grows → slot busier) is severed from both ends.

### D5: Readback maps batch: begin-all, then wait-once

`ConsumeReadback` currently maps the six body fields sequentially; each `mapAsync` may need one event round to deliver (~4 ms clamped), costing up to ~24 ms per step. `MemoryAllocation` gains a two-phase form: issue all pending maps without waiting, then wait for the batch. The per-step path becomes one round; the one-shot paths keep the existing synchronous form.

### D6: The run-loop helper is one seam-wide driver

A small shared utility: desktop runs `while (!done) tick();`, browser registers the tick with `emscripten_set_main_loop` (the `webgpu_clear_example` precedent). The two hand-rolled loops adopt it; the three duplicated browser data-root blocks become one utility consumed by all four browser-capable examples.

## Risks / Trade-offs

- [A work-done callback now registered on every submit] → ~2 registrations per frame, one allocation-free bookkeeping write in the callback; the render path already carried one. Verified acceptable against Dawn's callback handling; if it ever shows up in profiles, the ledger can be advanced by the last registration only (ordered queue makes older callbacks redundant).
- [Browser cooperative waits hold the tick while physics runs] → identical to desktop blocking behavior by design; asyncify yields the event loop each round, so browser timers, input, and the completion delivery itself keep running. Input responsiveness during a long step is the same trade-off a desktop engine makes.
- [Native desktop WebGPU shares the changed sources but is not part of daily runs] → one smoke build of the non-emscripten WebGPU configuration is required before merging; its `wgpuInstanceWaitAny` path is deliberately untouched to keep that risk surface minimal.
- [`Fence` semantics now differ between "queue-wide" (old) and "per-submission" (new) on the browser] → every existing waiter is a slot-reuse or one-shot-submit call site, both of which *wanted* per-submission semantics; `WaitForIdle` (the only genuine queue-wide question) gets its answer from the ledger's idle comparison instead.
- [Asyncify/JSPI build configuration is load-bearing for the true wait] → already required by the existing `emscripten_sleep` usage; no new compiler feature is introduced.

## Migration Plan

1. Backend ledger + fence identity (D1–D3), desktop WebGPU smoke, then `PhysicsApp` fork deletions (D4), then readback batching (D5), then example loops + shared utilities (D6). Each step leaves the build green; the browser symptoms should measurably improve after step 2 and fully resolve after step 3.
2. Rollback is per-commit reverts; no data or config migrations exist.

## Open Questions

None — the decision set was grilled to closure (scope packaging, fence identity form, synchronous-contract preservation, readback batching, acceptance criteria). Two watch items, not open questions: the map-batching latency gain should be confirmed on the rigid body page, and the per-submit callback overhead should be spot-checked once before archiving.
