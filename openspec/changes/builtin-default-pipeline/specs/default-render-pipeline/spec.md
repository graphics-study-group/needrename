# default-render-pipeline

Delta spec for the engine's default frame pipeline being a builtin script asset. Change: `ComplexRenderGraphBuilder` is deleted; the default pipeline is `builtin://pipeline/default_pipeline.asset`, installed by the host through `MainClass::InstallDefaultPipeline`.

## ADDED Requirements

### Requirement: The default frame pipeline ships as a builtin script asset

The engine's default frame pipeline SHALL be a `ScriptAsset` registered in the builtin asset mount at `builtin://pipeline/default_pipeline.asset`, with its script source carried as a `.luau` extra-data sidecar. It SHALL build the frame the engine previously built in C++: the shadow-cascade passes, the main lit pass, the bloom compute pass, and a GUI overlay pass when the host has a GUI. The engine SHALL NOT ship a C++ implementation of the default pipeline.

#### Scenario: The builtin mount registers the pipeline

- **WHEN** `FileSystemDatabase::LoadBuiltinAssets` scans `builtin_assets/`
- **THEN** `pipeline/default_pipeline.asset` is registered with its GUID, like every other builtin asset

#### Scenario: The asset loads and compiles as a script

- **WHEN** a host obtains an `AssetRef` for the default pipeline and casts it to `ScriptAsset`
- **THEN** the asset loads, its source is read from the `.luau` sidecar, and its class (`DefaultPipeline`, defining `BuildGraph`) compiles

#### Scenario: The graph has the shipped structure

- **WHEN** the default pipeline asset builds its graph
- **THEN** the compiled graph's passes and declared access roles are, in order: the graph's synthetic source pass (buffer access), one shadow-cascade pass per budgeted light (depth attachment + model matrices read), the main lit pass (color attachment, depth attachment, shadow-map sampled reads, model matrices read), and the bloom pass (HDR sampled read, final color storage write)

#### Scenario: No C++ default pipeline exists

- **WHEN** the engine, its apps, its examples and its tests are inspected
- **THEN** no `ComplexRenderGraphBuilder` (or equivalent C++ default-pipeline builder) is declared or defined

### Requirement: Hosts install the default pipeline through one seam

`MainClass` SHALL expose `InstallDefaultPipeline()`, which resolves the builtin pipeline asset and installs the graph its script builds, atomically: on any failure (asset not registered, script runtime not initialized, script error, compilation failure) it SHALL leave the previously installed graph untouched, report at critical level, and return false. The installed graph SHALL be readable through `MainClass::GetRenderGraph()` and `MainClass::GetFinalColorAttachmentId()`, and the host SHALL NOT need to hold a second ownership of it.

#### Scenario: A host installs the default

- **WHEN** a host calls `InstallDefaultPipeline()` after loading the builtin assets with the script runtime initialized
- **THEN** the default pipeline's compiled graph is installed, `HasRenderGraph()` is true, and `GetRenderGraph()` returns it

#### Scenario: Failure keeps the previous graph

- **WHEN** `InstallDefaultPipeline()` is called with the builtin mount absent, or with a pipeline script that throws
- **THEN** the previously installed graph keeps rendering, a critical message names the failure, and the call returns false

#### Scenario: A level's pipeline wins

- **WHEN** a level carrying `LevelAsset::m_pipeline_script` loads and the host then wants a default
- **THEN** the level's graph is already installed and `HasRenderGraph()` lets the host skip installing the default

#### Scenario: Nothing installed is reported, not crashed

- **WHEN** the frame loop runs with no graph installed
- **THEN** it reports at critical level that no render graph is installed and skips frames, without dereferencing a null graph

#### Scenario: Graph outlives nobody

- **WHEN** a host shuts the script runtime down
- **THEN** it clears the installed graph first (the graph holds the pipeline script's callbacks), and `MainClass`'s own teardown clears it before the render system is destroyed

### Requirement: A pipeline script is configured by the host

The options a host supplies to a pipeline build SHALL reach the script as ordinary instance fields: the linear background colour (`self.background`), the `MainClass::DiagnosticSkip` bits (`self.skip`), and whether the host draws a GUI overlay (`self.gui_overlay`). The framework SHALL carry these as its own option struct, so it does not depend on the script module. The diagnostic bits SHALL be derived by `MainClass`; the background colour and the overlay statement SHALL be host-supplied, because only the host knows its clear colour and whether it created a GUI backend.

#### Scenario: Skip bits reach the script

- **WHEN** `MainClass::SetDiagnosticSkip` names the compute passes and the default pipeline is installed
- **THEN** the graph the script builds contains no bloom pass, and the lit and shadow passes remain

#### Scenario: The overlay is declared only when the host draws one

- **WHEN** a host that never created a GUI backend (a windowed run with the ImGui backend absent, or a headless run) installs the default pipeline
- **THEN** `self.gui_overlay` is false, the script declares no GUI overlay pass, and the graph is the headless form

#### Scenario: A GUI host gets the overlay pass

- **WHEN** a host states that it draws an ImGui overlay (`SetPipelineGuiOverlay(true)`) and installs the default pipeline
- **THEN** the installed graph declares the GUI overlay pass after bloom, loading and storing the final color target


#### Scenario: The host's clear colour reaches the script

- **WHEN** a host calls `SetPipelineBackgroundColor` before installing a pipeline
- **THEN** the installed graph's lit pass clears the HDR color target with those components
