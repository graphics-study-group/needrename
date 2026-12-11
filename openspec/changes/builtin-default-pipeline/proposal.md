## Why

The engine now has two implementations of the same frame: `ComplexRenderGraphBuilder`
in C++ and `builtin_assets/pipeline/default_pipeline.luau` as a script. They were
kept side by side only while the script port soaked, and the cost of that is exactly
what the pilot measured: every pipeline change has to be written twice, and the
fallback silently lags the asset that is supposed to replace it. The pilot has held
(structural equivalence, validation-clean headless frames, type-checked script), so
the C++ default pipeline is now dead weight with a deprecation banner.

The engine's default frame pipeline should be what every other pipeline already is:
an asset. Builtin, versioned, inspectable, replaceable per level, and authored in
the same language as the level that overrides it.

## What Changes

- **The default pipeline ships as a builtin script asset**:
  `builtin_assets/pipeline/default_pipeline.asset` plus its `.luau` source sidecar,
  registered by `FileSystemDatabase::LoadBuiltinAssets` like every other builtin.
- **`ComplexRenderGraphBuilder` is deleted** (`engine/Framework/Tools/`), together
  with its bloom-kernel ownership and its two dozen includes.
- **`MainClass` owns the seam**: `InstallDefaultPipeline()` builds and installs the
  builtin asset's graph, `GetRenderGraph()` / `GetFinalColorAttachmentId()` let a
  host render the graph it installed, and `SetPipelineBackgroundColor` supplies the
  clear colour. The pipeline-script factory gains the host options
  (`PipelineBuildOptions`: background, diagnostic skips, GUI overlay).
- **All call sites install instead of build**: the physics app, the external-resource
  example and the windowed tests call `InstallDefaultPipeline()` when the level named
  no pipeline; the physics app stops keeping a second ownership of the graph, which
  also removes a latent null dereference when a level did install a script.
- **The structural oracle becomes recorded data**: the pilot's C++-vs-script
  comparison is replaced by `default_pipeline_test`, which holds the builtin asset's
  graph to the pass structure captured from the C++ builder before it was deleted.
- **No silent fallback**: a host that installs nothing now logs a critical message
  and skips frames instead of dereferencing a null graph.

## Capabilities

### New Capabilities

- `default-render-pipeline`: the engine's default frame pipeline is a builtin script
  asset, installed by the host through one seam, configured by host-supplied options,
  and replaceable per level.

### Modified Capabilities

- `render-graph-model-matrix-input`: the requirement is now stated on the default
  pipeline script (it imports the render-owned buffer through the facade) instead of
  on a C++ builder that no longer exists.
- `resizable-render-targets`: the record-time-size requirement is stated on the
  default pipeline asset.
- `headless-present-pipeline`: the scenario that named `BuildDefaultRenderGraph` is
  restated for the asset-built default graph.

## Impact

- Code: `engine/Framework/MainClass.{h,cpp}` (install seam, accessors, options),
  `engine/Script/ScriptRuntime.cpp` (factory option mapping), deletion of
  `engine/Framework/Tools/ComplexRenderGraphBuilder.{h,cpp}`, `app/physics/PhysicsApp.cpp`,
  `example/external_resource_loading_example/main.cpp`, two windowed tests.
- Data: `builtin_assets/pipeline/` gains an `.asset` and renames the script to its
  sidecar name; the staged data root and the install tree carry it automatically.
- Tests: `script_pipeline_pilot_test` is replaced by `default_pipeline_test` (suite
  size unchanged); `luau_analyze_pipeline_scripts` points at the sidecar.
- Behaviour: the default pipeline now honours `self.skip` / `self.background` /
  `self.gui_overlay`, which the C++-built graph took from C++ state; a diagnostic run
  and the ImGui overlay therefore work the same way through either path.
- Not in scope: the editor's `EditorRenderGraphBuilder` (`app/editor`) stays C++ for
  now; its migration is its own change. No new script surface is introduced — the
  facade is unchanged.
