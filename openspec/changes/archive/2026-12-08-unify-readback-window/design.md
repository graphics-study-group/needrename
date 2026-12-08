# Design: unify-readback-window

## Context

After `fix-webgpu-completion-semantics`, completion has exactly one source of truth: the submission's completion, observed through the fence, the ledger, or `on_complete`. Readback has not caught up. The seam still splits "device-written bytes become host-readable" across two function families, one per platform — Vulkan answers it with `InvalidateMemory` over a permanently open mapping, WebGPU with `BeginReadback`/`PrepareReadback`'s asynchronous map delivery — so each backend carries real implementations in one family and documented no-ops in the other. The WebGPU memory layer still owns two event-pump loops (`PrepareReadback`'s wait phase and `GetVMAddress`'s inline lazy-map branch, which the screenshot path via `GetRenderOutput` still depends on), duplicating the one cooperative wait the previous change established in `WaitForFence`.

The platform models explain the split. Vulkan's map is a pure CPU operation: it answers "pointer, now and forever" and never answers readiness — callers' fence waits do (execution sync), and invalidate covers the cache half (usually free on coherent memory). WebGPU refuses that decomposition: there is no synchronous map; `mapAsync` is registration whose callback fires only when all submitted uses of the buffer complete — the completion wait is built into the window — and a mapped or pending-map buffer cannot be used by device work. So the window itself is the synchronization on WebGPU, which is why waits crept into the memory layer on that side only.

The key consequence: on the single ordered queue, with the pool's release-before-reuse discipline, `mapAsync`'s resolve condition ("all submitted uses complete") equals "the submission that carried the copy completed". The window is therefore a completion rider — it can be armed at submit and delivered with completion, exactly like the ledger callback.

One more measured fact completes the context (2026-12-07, temporary instrumentation, since reverted): the browser physics page still spends ~50–56 ms per frame against ~2.9 ms on desktop Vulkan, and the split attributes ~48 ms of it to the two waits this area regulates — `WaitForIdle` ~20 ms, `WaitForFence` ~28 ms — while the GPU's own work is ~2 ms. The window semantics were never the cost; the wait *form* is. The sleep-poll loop pays twice: each round costs a `setTimeout(0)` clamp (~4–5 ms), and the completion notification chain (GPU process → IPC → renderer task → promise → ready mark, ~15–20 ms wall) is re-queried by every round's snapshot instead of being waited on once. The port now ships the primitive that pays once — the browser's `wgpuInstanceWaitAny` is a single async suspension woken by the future's real JS promise — so completing the regulation of fence, idle, and readback access includes replacing the regulated wait form itself. Without that, the seam is honest but the product stays slow.

## Goals / Non-Goals

**Goals:**

- One readback vocabulary that both backends implement honestly: declare on the submission, arm at submit, deliver at completion (Vulkan: invalidate; WebGPU: map delivery), read poll-shaped, release.
- The memory layer owns no waits: zero pump loops in `MemoryAllocation` on any backend; `GetVMAddress` never arms a map and never waits, on any backend.
- Consumers keep their established disciplines minus ceremony: the frame pump stays skip-not-wait, `PhysicsApp::Step` keeps its true wait and synchronous contract; `Begin`/`Prepare`/manual-`Invalidate` retire; the screenshot inline spin dies.
- The engine's only wait remains `WaitForFence`.
- A wait pays the completion chain once, not once per poll round: the cooperative waits suspend through the platform's future wait on both targets, and no platform sleep primitive remains on the per-frame path.

**Non-Goals:**

- The write path — already unified (Vulkan map+flush, WebGPU shadow+queue-write), untouched.
- Retiring `Flush`/`Invalidate` as general memory-hygiene operations — `IndexedBuffer` uses `Invalidate` for slices; only the readback ceremony use retires.
- Running user readback callbacks from inside the event pump — delivery is bookkeeping; user code runs at the consumer's observation point.
- Pipelining the readback — consuming the previous frame's window inside `Step` instead of waiting for this frame's would remove the wait entirely, but it restructures `Step`'s synchronous contract and its consumers' shape; it is the known follow-up change, deliberately not this one.
- Removing `ReleaseReadback`'s Vulkan no-op — "this backend's window never closes" is a platform fact; it stays, as the one documented no-op.

## Decisions

### D1: Readbacks are declared, not tracked

`Rhi::Submission` gains a `readbacks` list the caller fills at submit. The submission envelope is already a declaration carrier — `waits`, `signals`, and `on_complete` are all caller-declared metadata the backend never verifies against the command buffers' contents — and the caller is the party that recorded the copies, so it already knows the destinations. No resource-usage tracking is introduced anywhere.

*Alternatives rejected:* backend usage tracking (command buffers are opaque recorded blobs; no tracking exists; the caller's knowledge is already exact and free); a `DeviceContext`-level registration API (it still needs a submission to bind to — "when does this window open?" is answered by a submission — so the field is the natural binding point).

### D2: Arming happens at submit, immediately after the queue submit

WebGPU: `Submit` issues `wgpuQueueSubmit`, then arms `mapAsync` for each listed buffer. The ordering is load-bearing — arming before the queue submit would present an idle buffer to the map, which would resolve immediately and open the window before the copy is guaranteed. Armed after the submit, the resolve condition includes the just-submitted copy, and on the ordered queue with pool discipline that is exactly the submission's completion. `Submit` runs in caller code, outside the device's event dispatch, which is the one context this port accepts map requests from.

Vulkan: there is nothing to arm — the mapping is permanent. The list rides the submission's existing completion bookkeeping (the hook that runs `on_complete`) as an invalidate payload.

*Alternative rejected:* arming lazily at the caller's wait point (after `WaitForFence` observes completion) — it serializes the map's delivery rounds after completion instead of overlapping them, reintroducing the per-read event-round stacking that `fix-webgpu-completion-semantics` D5 was built to collapse.

### D3: Delivery is bookkeeping; reading is a consumer-side act

The WebGPU map callback fills the mapped pointer and sets a window flag — nothing else — inside the event pump; the Vulkan completion hook invalidates the listed ranges. User readback code never runs inside the dispatch: this port rejects maps issued from inside dispatch, and callback bodies (release, pool return, next-copy triggering) touch GPU state. Reading happens at the consumer's observation point, outside the pump.

The read primitive is `GetReadbackAddress()`: poll-shaped, null until the window is delivered, no side effects — the window analog of a zero-timeout fence poll. `GetVMAddress` keeps returning the pointer when a window exists (host-write shadow windows and delivered readback windows converge on it) but never arms and never waits on any backend; its inline readback branch is deleted.

*Alternative rejected:* a fully callback-driven readback API (`RequestReadback(buffer, callback)` as the only surface) — the step path's synchronous contract ("when `Step` returns, state is settled") would have to wrap the callback back into a wait, and the frame pump already has its callback discipline above the seam. One mechanism, two consumption disciplines.

### D4: The Vulkan rider is invalidate at completion

At the completion observation point the backend invalidates the listed ranges, absorbing the cache-coherence ceremony that `PhysicsApp::ConsumeReadback` currently performs manually. This is a correctness upgrade (non-coherent memory becomes correct without the caller knowing) as well as ceremony removal. Whether memory is coherent stays backend knowledge; callers stop needing it. The exact hook position is verified during implementation — it is the point where `on_complete` already runs, between completion and any host read that follows the observation.

### D5: Same-drain delivery is expected; fallbacks are pre-designed

The work-done callback and the map callbacks are expected to co-deliver in one `wgpuInstanceProcessEvents` drain, driven by the same completed queue work. This port has known quirks (an idle-queue work-done callback has been seen not to fire), so task 1 spikes it. The design never depends on the outcome: if delivery lags, the frame pump keeps the registry queued and retries next tick (skip-not-wait preserved), and the step path performs one cooperative delivery wait adjacent to its completion wait, using the shared wait primitive — never a memory-local loop.

*Spike outcome (task 1, recorded 2026-12-06): same-drain holds.* A throwaway browser page (`webgpu_readback_spike`, run under headless Edge / emdawnwebgpu) submitted one buffer-to-buffer copy into a readback target, armed `mapAsync` immediately after `wgpuQueueSubmit`, and registered the submission's work-done callback; in two runs both callbacks fired in the same process-events drain (round 4 and round 6 respectively, each run reporting both in one round), and the delivered window held the copied bytes (a magic value read back intact). The fallback width therefore collapses to the narrow case: no cooperative delivery round is added to the step path, and the frame pump keeps only its undelivered-window retry (skip-not-wait) as the designed safety, not as observed behavior.

### D6: Release discipline is platform law and already maintained

A mapped or pending-map buffer must not appear in later submissions. The existing pool discipline already satisfies this — `RecordBodyStateCopy` releases at record time before the next copy targets the buffer, and the registry releases after each callback — and `ReleaseReadback` on an already-unmapped buffer is a no-op, so double-release is harmless. The discipline is platform law on WebGPU, not an engine choice; the tests that pin it (`readback_state_machine_test`'s second frame) keep passing under the new surface.

Edge case: an empty submission (no valid command buffers) ignores the `readbacks` list, consistent with the ledger rule that an empty submit consumes no identifier and registers no callback — there is no work to observe, hence nothing to arm.

### D7: The wait primitive is the platform's future wait, on both targets

The measured browser frame attributes the cost to the wait form, not the window (see Context): the sleep-poll loop pays a `setTimeout(0)` clamp per round and re-queries a ~15–20 ms notification chain several times instead of waiting on it once. The port now ships the primitive that pays once. `wgpuInstanceWaitAny` on the browser is one `Asyncify` suspension woken by the future's real JS promise — `emwgpuWaitAny` in the port's bindings is `Asyncify.handleAsync` + `Promise.race` over the promises `buffer.mapAsync()`/`queue.onSubmittedWorkDone()` already return (verified in the port source: Dawn v20261105.214757 in the current emsdk).

The desktop branch of `WaitForFence` already implements the shape to adopt: arm a wait-only work-done future, hand the caller's budget to `wgpuInstanceWaitAny`, pump once afterwards — the pump being where the submit-registered completion callback and the same drain's riders arrive (D5's same-drain outcome). The browser branch becomes that same code: the `__EMSCRIPTEN__` poll branch dies, and the wait path carries no platform sleep primitive on either target. `WaitForIdle` takes the same form inside its ledger loop — arm, wait, pump, re-check — with the loop kept as the safety net; its per-frame `__EMSCRIPTEN__` split dies with it, taking the `emscripten.h` include in `DeviceContext.cpp` along (nothing else there suspends).

Consumption correctness never depends on the wait: the readback guard is the map callback's window flag (D3), so the fence wait governs *when the caller asks*, never *whether the bytes are readable*. Even a work-done future whose timing diverges from the ledger's observation can only shift latency.

*Alternatives rejected:* keeping the poll form and pipelining the readback instead — pipelining removes the wait from the frame entirely but restructures `Step`'s synchronous contract and its consumers, a separate change by design; the wait swap is orthogonal and smaller. Waiting on the submit-armed work-done future instead of arming a wait-only one at wait time — the wait-time arming carries "all work up to now" semantics that cover the fence's submission on the ordered queue and is the form the desktop branch already proved; the submit-armed future would couple the generic fence wait to per-submission bookkeeping the ledger already owns.

*Swap outcome (tasks 9–12, recorded 2026-12-07): the single wait form is in, and the browser frame rate more than doubled.* The browser physics page, measured with the same temporary instrumentation as the baseline (idle / record-submit / fence / consume, 60-frame windows, removed afterwards): `WaitForIdle` ~20 ms → **~0.3 ms**, `WaitForFence` ~28 ms → **~15 ms** (one suspension paying the notification chain once, the shape the Context predicted), record+submit ~6.3 ms unchanged, per-frame wall ~33 ms — the page's frame rate goes **~16 fps → ~30 fps** (rAF-quantized in this environment; the step's own work is ~22 ms of it). The three-page control comparison holds: `webgpu_clear_example` presented its 30 frames in 482 ms (≈62 fps, at the environment's pace ceiling, baseline 60.1) and `editor_run_game_example` steadied at **60.0 fps** (baseline 60.0), while the physics page's body-state probe lines kept advancing and the bodies settled at rest height — `Step`'s synchronous contract unchanged, and no exception or unwind of any kind across the runs. Regression: the full Vulkan desktop suite and the full native desktop WebGPU suite (69 tests) are green on the final tree. Two pre-existing test debts surfaced by the first full WebGPU-desktop run of the fence-wait era were fixed here: `webgpu_submission_path_test` 1.3 still pinned the fence-less era's "unstamped fence polls complete" (now pinned to the reset-fence poll reading not-complete, which is the Vulkan-mirroring stamp semantics the previous change established), and five windowed tests declared a frame readback every frame — a shape that races the map's delivery against the next frame's submit (a buffer whose window is open or pending must not appear in a submission, and a skip-not-wait loop cannot release a per-frame window) — each now declares the capture on the run's final frame-completion submission and releases after its read.

### D8: The browser instance requests TimedWaitAny; a spike gates the swap

`wgpuInstanceWaitAny` with a nonzero timeout is an instance feature: the port's `wgpuCreateInstance` accepts `TimedWaitAny` whenever the build carries Asyncify (the browser build does — `emscripten_sleep` is already in use), with `requiredLimits` optional (default max count 64), and the port's wait answers `WGPUWaitStatus_Error` without it. The comment in `CreateWebGPUInstance` claiming "the browser port offers neither the feature nor the blocking wait" predates this port revision and is wrong; the request becomes uniform with the desktop's existing `wgpuHasInstanceFeature` guard, and `UINT64_MAX` reaches the port's "wait until completion" clamp (the race carries no timeout promise), preserving the no-give-up budget the fence requirement pins.

One platform gray area gates the swap: suspending through `Asyncify.handleAsync` *inside an Emscripten main-loop callback* has a reported failure (emscripten #24154, closed against the JSPI-focused #22493; plain-Asyncify suspension in this exact context is what `emscripten_sleep` already does every round, and the `wasm_webgpu` library ships the handleAsync form routinely). Task 8 spikes it on a throwaway page before any engine change. If the spike fails, the poll form stays and the fix escalates to readback pipelining instead — the recorded outcome decides, the same way D5's spike decided the fallback width.

*Spike outcome (task 8, recorded 2026-12-07): the swap is safe and fast.* A throwaway page (direct em++ build with `--use-port=emdawnwebgpu -sASYNCIFY`, no engine tree changes) created the instance with the `TimedWaitAny` feature (`wgpuHasInstanceFeature` answered yes before creation, confirming the uniform guard for task 9), then inside an `emscripten_set_main_loop` callback ran 5 warmup plus 60 measured rounds, each submitting one identical 256-byte copy: phase W waited on a wait-only work-done future through `wgpuInstanceWaitAny`, phase M on a `mapAsync` future armed after the submit (reading the mapped bytes afterwards via the const range), phase P on the engine's current form (`ProcessEvents` + `emscripten_sleep(0)` poll on a submit-armed AllowProcessEvents work-done). Three complete runs: no unwind error of any kind across ~120 suspensions inside the main-loop callback, every `wgpuInstanceWaitAny` answered `Success`, the mapped bytes held the seeded magic on every M round, and the wall times were W ≈ 2.9–3.5 ms and M ≈ 2.9–3.1 ms against P ≈ 9.7–11.0 ms over 8–9 poll rounds — one suspension beats the poll loop ~3.5× for identical work, and the M wait includes the map delivery itself. Spike footnotes for the record: read-mode mappings are const ranges on this port (the mutable `GetMappedRange` rejects them — the engine's `MemoryAllocation` already reads via the const range), and `wgpuQueueWriteBuffer` requires `CopyDst` on its target. The engine swap proceeds (tasks 9–12).

## Risks / Trade-offs

- [Same-drain delivery may not hold on this port] → spike is task 1; fallbacks are designed and narrow (retry next tick / one cooperative round); worst case is one frame of extra readback latency in the frame pump.
- [A caller misdeclares a buffer the submission does not fill] → the map resolves immediately and the window opens with pre-fill bytes — the same trust class as a wrong `waits` or `signals` declaration. Mitigated by documentation on the field and by classification: only buffers created as readback targets (`ReadbackFromDevice`) are armable; declaring anything else is rejected with a diagnostic.
- [Vulkan invalidate hook position needs verification] → the task that wires the rider verifies the completion observation point (`on_complete`'s execution site) first; the rider rides whatever that hook is.
- [Six `mapAsync` registrations per physics step on the browser] → identical count to the retired D5 batch; each callback body is one flag write and one pointer query.
- [Native desktop WebGPU shares the changed sources but is not part of daily runs] → one smoke build of the non-emscripten configuration before merging, as in the previous change.
- [`GetVMAddress`'s inline branch removal is in-repo breaking] → all consumers are enumerated: the screenshot path (converts: its submission lists `render_staging`), the tests updating their pinned shape, and no others.
- [Asyncify suspension inside the browser main loop may unwind unsafely] → task 8 spikes it on a throwaway page before any engine change; failure keeps the poll form and escalates the frame-rate fix to readback pipelining instead.
- [The wait swap touches verified code paths] → the form being adopted is `WaitForFence`'s desktop branch, already proven there; `WaitForIdle`'s native desktop WebGPU form changes with it and is covered by the smoke build; Vulkan shares none of these sources.
- [A work-done future may resolve at odds with the ledger's observation] → consumption correctness rides the map window flag (D3), never the fence wait; the ledger advance stays behind the submit-registered callback the wait's pump delivers, so the divergence can only shift latency, not bytes.

## Migration Plan

1. Spike: same-drain delivery (task 1; outcome only narrows or widens the fallback code).
2. Seam field + WebGPU arming + map-callback bookkeeping; memory API surface change (`GetReadbackAddress`, retire `Begin`/`Prepare`, delete the inline branch).
3. Vulkan completion rider (invalidate).
4. FrameManager registry (carry readbacks; drop `PrepareReadback`; undelivered retries).
5. PhysicsApp (Step lists the six staging buffers; `ConsumeReadback` folds to memcpy; manual `Invalidate` retires) and the screenshot capture path.
6. Tests update, native desktop WebGPU smoke, acceptance (browser rigid body page, `mrt_test` dump path, full `ctest`).

Each step leaves the build green; rollback is per-commit reverts; no data or configuration migrations exist.

The frame-rate half extends the plan (the window half above is complete and verified):

7. Spike the future wait inside the browser main loop (task 8; the outcome gates the swap, exactly as task 1 gated the fallback width).
8. Instance feature and wait swap: the uniform `TimedWaitAny` request, `WaitForFence`'s single wait implementation, `WaitForIdle`'s same-form drain (tasks 9–11).
9. Re-measure the browser frame splits and the three-page comparison; full desktop regression and browser acceptance (task 12).

## Open Questions

None blocking. Two spikes decide fallbacks, never the design: same-drain delivery (task 1, decided — same-drain holds) and the future wait inside the browser main loop (task 8; failure keeps the poll form and escalates the frame-rate fix to readback pipelining, the pre-decided fallback).
