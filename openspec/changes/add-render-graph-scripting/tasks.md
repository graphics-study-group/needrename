## 1. Facade

- [x] 1.1 Implement builder-facade closures (create/import textures with scale, request transient buffers, declare passes with accesses/attachments, build), and verify a headless script compiles a two-pass graph with one transient texture and one transient buffer
- [x] 1.2 Implement the pass-callback wrapper and command-recording table (renderer-list drawing by tag, single-mesh draw, color blit, skybox/GUI one-liners, string-keyed compute dispatch), and verify a script pass records the same command set as a C++ twin pass on a headless frame
- [x] 1.3 Audit the bound surface against the red lines, and verify no barrier/descriptor-set/frame-lifecycle/present-access entry point exists (documented exclusion list)

## 2. Pipeline kind and level selection

- [x] 2.1 Implement the pipeline-script kind with atomic install, and verify a failing build keeps the previous graph with a critical log while the loop continues
- [x] 2.2 Add the optional `LevelAsset` pipeline-script reference with C++-builder fallback, and verify a level with the reference installs the script graph and a level without keeps the default (requires the present-last-access direct fix to have landed; verify the engine-derived access reaches frame completion)
- [x] 2.3 Implement pass-error containment, and verify a mid-recording throw submits the partial frame, disables that pass, and keeps other passes running

## 3. Pilot port

- [ ] 3.1 Port the default pipeline to a shipped script (shadow-cascade module, main lit, bloom, GUI overlay, diagnostic toggles), and verify the feature-parity checklist items all render in a windowed run — ported and structurally verified; the windowed visual pass is in 3.4
- [x] 3.2 Add the structural-equivalence test (compile script and C++ default graphs, diff pass names and declared accesses), and verify it passes
- [ ] 3.3 Run the pilot under Vulkan validation including window resize, and verify zero synchronization errors with no rebuild path — **headless frames record under the validation layers; the resize run needs a window**
- [ ] 3.4 Record the manual A/B comparison (script vs C++ default) in the change documentation — **the automated structural equivalence and the pilot record are in the design notes; the visual A/B is a manual step**

## 4. CI and deprecation notes

- [x] 4.1 Add the `luau-analyze` ctest over shipped pipeline scripts and engine declarations, and verify it runs green on a native test preset
- [x] 4.2 Add deprecation notes to the C++ default builder and a migration note in the docs, and verify removal is recorded as a follow-up pending pilot soak
