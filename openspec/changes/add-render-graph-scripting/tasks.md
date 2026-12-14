## 1. Facade

- [ ] 1.1 Move the builder facade into Framework and use host bindings. Verify the two-pass texture/buffer example builds without exposing Render or Framework in EngineScript.
- [ ] 1.2 Bind pass callbacks to their originating VM, renderer, camera query and optional GUI. Migrate `script_pipeline_test` and verify C++ twin commands and release on replacement and failed candidates.
- [x] 1.3 Audit the bound surface against the red lines, and verify no barrier/descriptor-set/frame-lifecycle/present-access entry point exists (documented exclusion list)

## 2. Pipeline kind and level selection

- [ ] 2.1 Wire the Framework builder to the managed VM together with the builtin direct-install migration. Test that a failed install preserves graph and present handle, and callback references retire before VM shutdown.
- [ ] 2.2 Verify level override and absence on a fresh host, atomic failure and engine-derived present access. Confirm there is no C++ default fallback.
- [x] 2.3 Implement pass-error containment, and verify a mid-recording throw submits the partial frame, disables that pass, and keeps other passes running

## 3. Pilot port

Task 3.2 records the original pilot at `7716f467`. Its successor is the builtin change's captured-structure check.

- [ ] 3.1 Port the default pipeline to a shipped script (shadow-cascade module, main lit, bloom, GUI overlay, diagnostic toggles), and verify the feature-parity checklist items all render in a windowed run — ported and structurally verified; the windowed visual pass is in 3.4
- [x] 3.2 Add the structural-equivalence test (compile script and C++ default graphs, diff pass names and declared accesses), and verify it passes
- [ ] 3.3 Run the pilot under Vulkan validation including window resize, and verify zero synchronization errors with no rebuild path — **headless frames record under the validation layers; the resize run needs a window**
- [ ] 3.4 Complete the shared windowed acceptance record in design.md using the C++ baseline at `7716f467`. Include captures, parity checklist and resize validation for builtin task 6.4.

## 4. CI and deprecation notes

- [ ] 4.1 Update analyzer inputs for the new Framework declarations. Verify `luau_analyze_pipeline_scripts` passes on a native preset.
- [x] 4.2 Historical pilot at `7716f467` documented deprecation. The builtin change subsequently removed the C++ builder.
