# Tasks: fix-webgpu-completion-semantics

## 1. Backend fence identity (design D1)

- [x] 1.1 Add `last_submission_id` to the WebGPU `Fence::impl` state with an unstamped default that reads complete, and a reset sentinel that reads not-complete
- [x] 1.2 Make `Fence::GetHandle()` return the flattened state pointer through the `FromWgpu`-style helpers; delete the "invalid handle" comment block in `Fence.cpp` that documents the old lie
- [x] 1.3 Verify the seam is untouched: `ObjectHandle<FenceHandleTag>` gains no new members; Vulkan's `ToVulkanFence` path is not recompiled differently

## 2. Completion ledger and submit-time registration (design D2)

- [x] 2.1 Add `next_submission_id` / `last_completed_id` to `DeviceContext::impl`; retire `submissions_since_completion` and the idle-queue work-done special case
- [x] 2.2 In `Submit`: assign an id on every real `wgpuQueueSubmit` segment batch (one id per `Submit` call, not per segment), register the work-done callback unconditionally, stamp the caller's fence, and run `submission.on_complete` from that callback
- [x] 2.3 Keep the empty-submit early return unbooked: no id consumed, no callback registered, fence unstamped
- [x] 2.4 Make `WaitForIdle` answer from the ledger (`last_completed_id == next_submission_id - 1`) instead of a single process-events pass, keeping the parked-release and arena-idle calls after it

## 3. WaitForFence rework (design D3)

- [x] 3.1 Zero timeout: return `fence.stamp <= last_completed_id` — no pumping, no `emscripten_sleep`, no callback registration
- [x] 3.2 Browser nonzero timeout: loop process-events + `emscripten_sleep(0)` with no budget until the ledger observes the fence's submission; delete the `k_poll_budget_ns` give-up path
- [x] 3.3 Native desktop WebGPU: keep the `wgpuInstanceWaitAny` branch unchanged; confirm the shared code paths compile for both targets
- [x] 3.4 Smoke-build the native (non-emscripten) WebGPU configuration on MSVC and run one headless example

## 4. PhysicsApp synchronous contract (design D4)

- [x] 4.1 Delete the `#if defined(__EMSCRIPTEN__)` fork in `Step`'s fence wait — both platforms call `WaitForFence(handle, max)` and throw on failure
- [x] 4.2 Delete the `#if !defined(__EMSCRIPTEN__)` fork around `ConsumeReadback()` — both platforms consume immediately after the wait
- [x] 4.3 Move `ReportComplete(step_epoch)` behind the observed-completion guarantee (it now follows a successful wait on both platforms); keep the `AbandonEpoch` error path
- [x] 4.4 Run the eleven desktop `PhysicsApp` tests (`ctest` physics_app suite) and confirm the synchronous contract holds

## 5. Batched readback mapping (design D5)

- [x] 5.1 Split `BufferAllocation::PrepareReadback` into a begin phase (issue `mapAsync`, no wait) and a wait phase (pump + suspend until mapped)
- [x] 5.2 Rework `PhysicsApp::ConsumeReadback` to begin all six field maps first, then wait once for the batch
- [x] 5.3 Keep the one-shot paths (seed copy, screenshot capture) on the existing synchronous form

## 6. Example run loops and shared utilities (design D6)

- [x] 6.1 Add the shared run-loop helper: desktop `while` loop, browser `emscripten_set_main_loop` registration (the `webgpu_clear_example` precedent)
- [x] 6.2 Add the shared browser data-root utility; replace the three duplicated `DataRootForBrowser` blocks (`physics_rigid_body_example`, `editor_run_game_example`, `external_resource_loading_example`)
- [x] 6.3 Convert `physics_rigid_body_example` from `while` + `emscripten_sleep(1)` to the shared helper
- [x] 6.4 Convert `editor_run_game_example` from `while` + `emscripten_sleep(1)` to the shared helper
- [x] 6.5 Confirm `webgpu_clear_example` still builds after adopting the shared utilities where it duplicates them

## 7. Triple acceptance (grilling Q5)

- [x] 7.1 Browser symptom: run the rigid body page unpaused for 5 s, CDP-capture at t=0 and t=5s, confirm the captures differ (continuous presentation; the freeze is gone)
- [x] 7.2 Browser symptom: record before/after frame-rate from the example's per-60-frame position log and confirm a meaningful improvement
- [x] 7.3 Desktop regression: full `ctest` suite green, including the eleven `PhysicsApp` tests and the RHI suites
- [x] 7.4 Correctness: `?joints=1` joint smoke passes on the browser with unchanged reported errors
