# Tasks: unify-readback-window

## 1. Spike: same-drain delivery (design D5)

- [x] 1.1 Write a throwaway browser-build spike: submit one copy into a readback buffer with a work-done registration and a submit-time-armed `mapAsync`, then check in a single `wgpuInstanceProcessEvents` drain whether both callbacks fire in that same drain
- [x] 1.2 Record the outcome and decide the fallback width: same-drain (no fallback code) or lag-by-one (frame-pump retry plus one cooperative delivery round in the step path); fold the result into design.md D5
- [x] 1.3 Delete the spike code once the outcome is recorded

## 2. Seam field and WebGPU arming (design D1–D3)

- [x] 2.1 Add the `readbacks` field to `Rhi::Submission` (`engine/Rhi/RhiTypes.h`) with a doc comment stating declaration semantics (the caller recorded the copies), the readback-target-only rule, and the empty-submit behavior
- [x] 2.2 WebGPU `Submit`: after the queue submit, arm `mapAsync` for each listed buffer; report a diagnostic for a listed buffer that is not a readback target and do not arm it; skip arming entirely on an empty submit
- [x] 2.3 Rework the WebGPU map callback into bookkeeping-only: fill the mapped pointer, set the window flag, never run user code from inside the pump
- [x] 2.4 Document in `Submit` why arming must follow `wgpuQueueSubmit` (an idle buffer's map resolves immediately; the resolve condition must cover the submission's own copy)

## 3. Vulkan completion rider (design D4)

- [x] 3.1 Locate the Vulkan completion observation point (where `on_complete` runs today) and verify it sits between completion and any host read that follows the observation
- [x] 3.2 Ride the invalidate at that point for the listed ranges, so callers no longer perform `InvalidateMemory` ceremony for readback
- [x] 3.3 Keep Vulkan's readbacks handling consistent with the empty-submit rule: no command buffers means no arming and no rider

## 4. Memory API surface (design D3, D6)

- [x] 4.1 Add `GetReadbackAddress()` to `BufferAllocation` and `DeviceBuffer`: poll-shaped, null until the window is delivered, no side effects on any backend
- [x] 4.2 Delete `BeginReadback`/`PrepareReadback` from the seam (header, both backends, `DeviceBuffer` wrappers) and retire the WebGPU `map_pending`/`map_state` machinery
- [x] 4.3 Delete `GetVMAddress`'s inline readback branch (the lazy map plus pump loop); `GetVMAddress` now never arms and never waits on any backend
- [x] 4.4 Keep `ReleaseReadback` unchanged in contract (WebGPU unmap; Vulkan documented no-op) and verify double-release is harmless

## 5. FrameManager registry (design D3, D5)

- [x] 5.1 The registry submission carries the frame's readback buffers in `submission.readbacks`
- [x] 5.2 `CompleteFrame`: drop the `PrepareReadback` call; poll fence and window, then invoke callbacks outside the pump; a signaled fence with an undelivered window leaves the registry queued for the next frame
- [x] 5.3 Confirm `mrt_test`'s callback body needs zero changes (the window is open at its invocation point)

## 6. PhysicsApp and screenshot (design D2, D4)

- [x] 6.1 `Step`'s submission lists the six staging buffers in `readbacks`
- [x] 6.2 `ConsumeReadback` reduces to the memcpy fold: the `Begin`/`Prepare`/`Invalidate` calls are deleted; if the spike found lag, add the one cooperative delivery round adjacent to the existing completion wait
- [x] 6.3 The render capture submission lists `render_staging`; `GetRenderOutput` reads after `WaitForFrameCompletion` with no inline map
- [x] 6.4 Run the eleven `physics_app` tests (Release configuration) and confirm the synchronous contract is unchanged

## 7. Tests and acceptance

- [x] 7.1 Update `readback_state_machine_test` and `webgpu_submission_path_test` to the new pinned shape: submit-with-readbacks → completion wait → `GetReadbackAddress` → compare → release
- [x] 7.2 Update the `xpbd_contact_slot_init_test` and `xpbd_joint_color_regression_test` consumption sites to the same shape
- [x] 7.3 Smoke-build the native desktop WebGPU configuration and run one headless example
- [x] 7.4 Browser acceptance: the rigid body page unpaused presents continuously (CDP pair capture), and an `MRT_DUMP` run of `mrt_test` produces the expected whole-frame dump
- [x] 7.5 Full `ctest` green on Vulkan desktop (Release), including the `physics_app` suite and the RHI suites

## 8. Spike: the future wait inside the browser main loop (design D8)

- [x] 8.1 Write a throwaway emdawnwebgpu spike page (direct emcc build, no engine tree changes): create the instance with the `TimedWaitAny` feature, and inside an `emscripten_set_main_loop` callback submit one trivial command buffer, arm a wait-only work-done future, and call `wgpuInstanceWaitAny` on it
- [x] 8.2 Verify the async suspension unwinds and resumes safely from inside the main-loop callback (no "Uncaught (in promise) unwind"), and measure the wait's wall time against a sleep-poll loop performing the same wait
- [x] 8.3 Record the outcome in design.md D8 and decide: proceed to the engine swap, or keep the poll form and escalate the frame-rate fix to readback pipelining; delete the spike code once the outcome is recorded

## 9. Instance feature on the browser (design D8)

- [x] 9.1 `CreateWebGPUInstance`: request `TimedWaitAny` uniformly through the existing `wgpuHasInstanceFeature` guard — the `__EMSCRIPTEN__` half of the guard dies; verify the browser port answers yes when Asyncify is present (the spike's instance creation already proves the request path)
- [x] 9.2 Replace the outdated comment claiming the browser port offers neither the feature nor the blocking wait, citing the port's actual requirement (Asyncify at build time, `requiredLimits` optional)
- [x] 9.3 Verify a browser build's instance still creates and a `wgpuInstanceWaitAny` call no longer answers `WGPUWaitStatus_Error` — the browser physics page runs its waits through `wgpuInstanceWaitAny` end to end (a `WGPUWaitStatus_Error` would fail `Step` outright)

## 10. `WaitForFence`: one wait implementation (design D7)

- [x] 10.1 Delete the browser poll branch; the wait-only-future + `wgpuInstanceWaitAny` + completion-pump form becomes the single implementation for both targets
- [x] 10.2 Keep the poll semantics untouched: a zero timeout answers from the ledger, registers nothing, processes nothing, sleeps nowhere (pinned by `webgpu_submission_path_test` 1.3 on the desktop WebGPU config)
- [x] 10.3 Verify `UINT64_MAX` reaches the port's wait-until-completion clamp on the browser, preserving the no-give-up budget the fence requirement pins — every `Step`'s `UINT64_MAX` wait returned success on the browser run

## 11. `WaitForIdle`: the same form inside the ledger loop (design D7)

- [x] 11.1 Replace the browser's sleep-poll drain with arm-future + `wgpuInstanceWaitAny` + pump inside the existing ledger loop; the loop stays as the safety net, re-arming rather than sleeping
- [x] 11.2 Delete the `emscripten.h` include from `DeviceContext.cpp` — no platform sleep primitive remains on the per-frame path (zero `__EMSCRIPTEN__` branches left in the file; `DeviceInterface.cpp` keeps only the startup one-shot adapter wait and the Windows Dawn search paths)
- [x] 11.3 Confirm the native desktop WebGPU smoke build's idle path still drains (the form is shared now) — full desktop WebGPU `ctest` suite green

## 12. Frame-rate acceptance and regression

- [x] 12.1 Re-measure the browser physics page's per-frame splits with temporary instrumentation (idle / record-submit / fence / consume), restored afterwards; recorded against the measured baseline — see D7's outcome note
- [x] 12.2 Re-run the three-page control comparison (`webgpu_clear_example` / `editor_run_game_example` / physics) and record the physics page's new frame rate — see D7's outcome note
- [x] 12.3 Browser acceptance: the rigid body page unpaused presents continuously and the body-state probe lines still appear — `Step`'s synchronous contract is unchanged (probe z advanced, bodies settled at rest height, no exceptions across ~850 frames)
- [x] 12.4 Full `ctest` green on Vulkan desktop (Release); native desktop WebGPU smoke build green — both suites green on the final tree (WebGPU desktop 69/69; Vulkan full suite, the two standing disabled tests aside)
- [x] 12.5 Restore all instrumentation and verify the tree matches the change's expected diff
