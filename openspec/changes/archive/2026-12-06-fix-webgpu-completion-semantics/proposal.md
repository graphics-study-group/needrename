# Proposal: fix-webgpu-completion-semantics

## Why

The WebGPU backend reports completion by asking a queue-wide question ("is everything submitted so far done?") through a time-budgeted poll that gives up after ~2 ms. On the browser this conflates the three render-frame slots with every physics submission sitting on the one ordered queue: a frame slot is reported busy while any physics work remains queued, so the render loop drops frames; an ungated physics loop keeps the queue growing faster than the GPU drains it, so the rigid body page presents nothing at all until the user pauses it. The root cause is a fake fence — `Fence::GetHandle()` returns an invalid handle, and `Submit`/`WaitForFence` ignore the fence parameter entirely — which forces `__EMSCRIPTEN__` forks above the seam and feeds the epoch tracker completion reports it never observed.

The completion observation the backend needs already exists (the `on_complete` work-done callback path); it is registered lazily at wait time and then spun on, instead of registered at submit time and read as a flag.

## What Changes

- The WebGPU `Fence` gains a real identity: the handle wraps the fence state, each `Submit` stamps the fence with the id of the submission that carried it, and every real submit registers a work-done callback that advances a per-device completion ledger (`last_completed_id`).
- `WaitForFence(handle, 0)` becomes a pure flag read — the browser equivalent of `vkGetFenceStatus` — answering per-fence ("did this slot's submission complete") instead of queue-wide, with no event pumping and no sleep.
- `WaitForFence(handle, timeout > 0)` on the browser becomes a budget-less cooperative true wait (asyncify suspension; completion arrives through the event pump between rounds). The native desktop WebGPU path keeps `wgpuInstanceWaitAny` unchanged.
- `PhysicsApp::Step` keeps its synchronous host contract on both platforms: the two `#if __EMSCRIPTEN__` deviations (the 2 ms give-up poll and the deferred readback consumption) are deleted, so desktop and browser run the same code. The per-step physics queue depth is thereby bounded to one outstanding submission, which is what heals the rigid body freeze.
- Epoch completion reports become truthful: a report is issued only after the backend observed the submission's completion, aligning the browser with the existing `rhi-gpu-resource-retirement` requirement that "a report proves exactly the epoch it names".
- Readback consumption issues all six body-field `mapAsync` requests in one batch before waiting, collapsing up to six event-round waits per step into one.
- The physics and editor examples move from `while` + `emscripten_sleep` loops to `emscripten_set_main_loop` via a shared run-loop helper, and the three duplicated browser data-root blocks converge into one shared utility.
- Out of scope: `MainClass::MainLoop` browserization (no browser consumer), the remaining one-shot init-time spins (adapter/device requests, screenshot capture), and the browser `WaitForIdle` shortcircuit (documented as harmless: in-order queue plus submit-time-synchronous queue writes).

## Capabilities

### New Capabilities

- `webgpu-fence-completion`: per-submission completion tracking on the WebGPU backend — fence identity, submit-time callback registration, the completion ledger, poll-as-flag-read, the browser cooperative wait, and truthful epoch reports.

### Modified Capabilities

- `webgpu-backend`: the "Frame completion advances through callbacks" requirement is rescoped. Frame-slot paths keep skip-rather-than-wait; the blanket "browser product paths MUST NOT block on device completion" gives way to the cooperative wait for host-synchronous callers (cross-referencing `webgpu-fence-completion`); completion observation registers at submit time rather than at wait time.

## Impact

- `engine/Rhi/Backend/WebGPU/Device/Fence.cpp` — handle carries the fence state; `Reset()` stamps the not-yet-submitted sentinel.
- `engine/Rhi/Backend/WebGPU/Device/DeviceContext.cpp` — completion ledger, submit-time registration, `WaitForFence` rework; `submissions_since_completion` counter and its idle-queue special case retire.
- `engine/Rhi/Backend/WebGPU/Device/MemoryAllocation.cpp` — two-phase readback map (begin-all, then wait-once) for the per-step consumption path.
- `app/physics/PhysicsApp.cpp` — delete both `__EMSCRIPTEN__` forks; batch the six readback maps; report epochs only after observed completion.
- `example/physics_rigid_body_example/main.cpp`, `example/editor_run_game_example/main.cpp` — `emscripten_set_main_loop` via the shared driver; the shared data-root utility also replaces the copies in `webgpu_clear_example` and `external_resource_loading_example`.
- Desktop Vulkan path: untouched. Native desktop WebGPU (non-emscripten) shares the changed `DeviceContext` sources and needs one smoke build.
- No breaking API changes: the seam's `ObjectHandle` is unchanged (the WebGPU backend starts filling a value it was already allowed to fill); Python bindings and the eleven `PhysicsApp` desktop tests are unaffected by contract.
