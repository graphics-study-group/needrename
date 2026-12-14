## 1. The default pipeline as a builtin asset

- [x] 1.1 Add `builtin_assets/pipeline/default_pipeline.asset` (`Engine::ScriptAsset`, class `DefaultPipeline`, one `.luau` extra-data slot) and rename the script to its sidecar name `default_pipeline.0.luau`; refresh the file's header comment so it states that it *is* the default, not a pilot of one. Verify: `default_pipeline_test` finds it registered under the builtin mount and loads it as a `ScriptAsset`.
- [x] 1.2 Update the staging/install expectations: the staged data root carries both files (no rule change needed) and `luau_analyze_pipeline_scripts` points at the sidecar. Verify: `cmake --build --preset msvc-debug` stages `default_pipeline.asset` + `default_pipeline.0.luau`, and the analyze ctest passes.

## 2. The install seam

- [ ] 2.1 Move option assembly and direct invocation into MainClass and the Framework facade. Verify install returns false and logs on asset, VM and compilation failures while preserving the previous graph and handle.
- [ ] 2.2 Remove `PipelineScriptFactory`, its static storage and duplicate options. Verify no registration sites remain and `default_pipeline_test` covers skip bits, background and overlay.
- [x] 2.3 `MainClass::RunOneFrame`: skip the frame with one critical log when no graph is installed, instead of dereferencing it. Verify: the install-failure path is reported rather than crashing (covered by review; every host installs).
- [x] 2.4 Make the GUI overlay a host statement (`SetPipelineGuiOverlay`) instead of "a `GUISystem` exists". The windowed tests create the GUI system but never the ImGui backend, so deriving the flag from `gui != nullptr` declared an overlay pass that hung their frame loop; with the host stating it, both tests pass again and the physics app sets it from the same condition it creates the backend under, before the project loads. Verify: `project_loading_test` and `input_test` pass (they timed out before this).

## 3. Call sites

- [ ] 3.1 Migrate PhysicsApp to Framework lifecycle. Keep background and GUI setup before project load and graph selection at CommitScene. Test level override, headless and windowed paths and graph release before the VM.
- [ ] 3.2 Remove manual VM bootstrap and installed-graph teardown from external resource and editor examples. Preserve application type registration and release editor-owned resources first. Verify native examples and browser targets build.
- [ ] 3.3 Migrate project_loading and input windowed tests and default pipeline fixtures. Verify no per-host VM calls remain and exercise automatic graph and scene cleanup on normal and failed startup.
- [x] 3.4 Delete `engine/Framework/Tools/ComplexRenderGraphBuilder.{h,cpp}`. Verify: no reference remains outside archived OpenSpec history (`grep` over `engine/ app/ example/ test/ tools/`, plus a full build).

## 4. Tests

- [x] 4.1 Replace `script_pipeline_pilot_test` with `default_pipeline_test`: builtin registration, asset load, class name, compile, the golden pass structure, three headless recorded+presented frames, the skip/overlay options, and level-selection precedence. Verify: `ctest --preset msvc-debug -R default_pipeline_test` passes.
- [ ] 4.2 Run the migrated `script_pipeline_test` and confirm it still compares the facade to a C++ twin and covers failed installation and callback failure.
- [x] 4.3 Record the golden pass structure used by 4.1 in the change's design notes, with where it came from (captured from the C++ builder before deletion). Verify: `design.md` D6.

## 5. Documentation and specs

- [ ] 5.1 Update `docs/render_pipeline_scripts.md` for Framework-managed startup, options and teardown. Check the documented host sequence matches the migrated examples.
- [x] 5.2 Spec deltas: new `default-render-pipeline` capability; modified `framework-module` (layout, export contract), `physics-app` (commit installs the pipeline), `resizable-render-targets` (both size requirements), `render-graph-model-matrix-input` and `headless-present-pipeline` (requirements that named the builder, restated). Verify: `openspec validate builtin-default-pipeline --strict` is clean.
- [x] 5.3 Align level selection with explicit host installation in the open render-graph spec. Verify neither change requires a C++ default fallback.
- [x] 5.4 Changelog/consistency: `docs/render_pipeline_scripts.md` and the pipeline script's own header agree that the C++ builder is gone; the editor's `EditorRenderGraphBuilder` is called out as the remaining C++ builder, migrated by its own change.

## 6. Verification

Historical pre-migration evidence from this change recorded 98 tests, 100% passing with two intentionally disabled in Debug, a passing Release suite and a successful browser build. Rerun after the migration.

- [ ] 6.1 Rebuild and run `ctest --preset msvc-debug` after the coordinated migration. Record results including graph retirement and headless presentation.
- [ ] 6.2 Rebuild and run `ctest --preset msvc-release` after migration and record failures or pass totals.
- [ ] 6.3 Rebuild the emscripten preset after migration. Verify the static link has no reverse dependency.
- [ ] 6.4 Reference the shared evidence in `add-render-graph-scripting/design.md` for the same migrated revision. Confirm a windowed visual A/B with C++ baseline and a clean Vulkan resize run without rebuild. Leave open until both are recorded.
