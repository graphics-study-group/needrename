## 1. The default pipeline as a builtin asset

- [x] 1.1 Add `builtin_assets/pipeline/default_pipeline.asset` (`Engine::ScriptAsset`, class `DefaultPipeline`, one `.luau` extra-data slot) and rename the script to its sidecar name `default_pipeline.0.luau`; refresh the file's header comment so it states that it *is* the default, not a pilot of one. Verify: `default_pipeline_test` finds it registered under the builtin mount and loads it as a `ScriptAsset`.
- [x] 1.2 Update the staging/install expectations: the staged data root carries both files (no rule change needed) and `luau_analyze_pipeline_scripts` points at the sidecar. Verify: `cmake --build --preset msvc-debug` stages `default_pipeline.asset` + `default_pipeline.0.luau`, and the analyze ctest passes.

## 2. The install seam

- [x] 2.1 `MainClass`: add `PipelineBuildOptions` (background rgb, diagnostic skips, GUI overlay), `SetPipelineBackgroundColor`, `InstallDefaultPipeline`, `GetRenderGraph`, `GetFinalColorAttachmentId`; drop the `ComplexRenderGraphBuilder` forward declaration. `InstallPipelineScript` fills the skip/GUI fields itself and turns a factory exception into a critical log + `false` (atomicity holds across the asset load too). Verify: builds, and the tests below install through it.
- [x] 2.2 Extend `PipelineScriptFactory` with the options argument and map them in `ScriptRuntime`'s factory to `PipelineScriptOptions`, passing a null GUI system when the host has no overlay. Verify: `default_pipeline_test` shows the skip and overlay options changing the graph's pass list.
- [x] 2.3 `MainClass::RunOneFrame`: skip the frame with one critical log when no graph is installed, instead of dereferencing it. Verify: the install-failure path is reported rather than crashing (covered by review; every host installs).
- [x] 2.4 Make the GUI overlay a host statement (`SetPipelineGuiOverlay`) instead of "a `GUISystem` exists". The windowed tests create the GUI system but never the ImGui backend, so deriving the flag from `gui != nullptr` declared an overlay pass that hung their frame loop; with the host stating it, both tests pass again and the physics app sets it from the same condition it creates the backend under, before the project loads. Verify: `project_loading_test` and `input_test` pass (they timed out before this).

## 3. Call sites

- [x] 3.1 `PhysicsApp`: set the background colour before the project loads, install the default pipeline in `CommitScene` when the level named none, render `MainClass`'s graph (`GetRenderGraph` / `GetFinalColorAttachmentId`) instead of its own, and clear the graph before `ScriptRuntime::Shutdown`. Verify: physics app builds and its windowed/headless runs render.
- [x] 3.2 `example/external_resource_loading_example`: initialize the script runtime, install the default pipeline after the project loads, and drop the graph before shutting the VM down. Verify: the example builds for both Vulkan and the browser preset.
- [x] 3.3 `test/engine/windowed/{project_loading,input}_test`: same install path, with the VM started before the project loads and shut down after the graph is dropped. Verify: both build; they are windowed runs and stay manual.
- [x] 3.4 Delete `engine/Framework/Tools/ComplexRenderGraphBuilder.{h,cpp}`. Verify: no reference remains outside archived OpenSpec history (`grep` over `engine/ app/ example/ test/ tools/`, plus a full build).

## 4. Tests

- [x] 4.1 Replace `script_pipeline_pilot_test` with `default_pipeline_test`: builtin registration, asset load, class name, compile, the golden pass structure, three headless recorded+presented frames, the skip/overlay options, and level-selection precedence. Verify: `ctest --preset msvc-debug -R default_pipeline_test` passes.
- [x] 4.2 Keep `script_pipeline_test` (the facade twin) untouched: it still proves a script-built graph against a C++ reference graph, which is now the only graph-vs-graph equivalence in the suite. Verify: it passes unchanged.
- [x] 4.3 Record the golden pass structure used by 4.1 in the change's design notes, with where it came from (captured from the C++ builder before deletion). Verify: `design.md` D6.

## 5. Documentation and specs

- [x] 5.1 Rewrite `docs/render_pipeline_scripts.md`: the default is an asset, how a host installs it, what the level overrides, the host options, and the teardown requirement. Verify: no reference to the deleted builder remains in `docs/`.
- [x] 5.2 Spec deltas: new `default-render-pipeline` capability; modified `framework-module` (layout, export contract), `physics-app` (commit installs the pipeline), `resizable-render-targets` (both size requirements), `render-graph-model-matrix-input` and `headless-present-pipeline` (requirements that named the builder, restated). Verify: `openspec validate builtin-default-pipeline --strict` is clean.
- [x] 5.3 Amend the still-open `add-render-graph-scripting` delta spec so its "absent reference falls back" and "builder stays the fallback" wording points at this change instead of at a class that no longer exists.
- [x] 5.4 Changelog/consistency: `docs/render_pipeline_scripts.md` and the pipeline script's own header agree that the C++ builder is gone; the editor's `EditorRenderGraphBuilder` is called out as the remaining C++ builder, migrated by its own change.

## 6. Verification

- [x] 6.1 `cmake --build --preset msvc-debug` and `ctest --preset msvc-debug`: full suite green (suite size unchanged — one test replaced, not added). Result: 98 tests, 100% passed, 2 disabled by design.
- [x] 6.2 `cmake --build --preset msvc-release` and `ctest --preset msvc-release`: green. Result: 98 tests, 100% passed.
- [x] 6.3 `cmake --build --preset emscripten`: the browser preset still builds (the script module is already part of it).
- [ ] 6.4 Manual: windowed visual A/B of the default pipeline against a capture of the previous C++ default, and a Vulkan validation run across a window resize. Needs a window and a human; the headless path covers recording with validation enabled.
