# default-render-pipeline Specification

## Purpose

Define the builtin scripted frame, its host options, graph ownership and behavior when installation fails.

## Requirements

### Requirement: The default frame pipeline ships as a builtin script asset

The engine's default frame pipeline SHALL be a `ScriptAsset` registered in the builtin asset mount at `builtin://pipeline/deferred_pipeline.asset`, with its script source carried as a `.luau` extra-data sidecar. Hosts MAY explicitly select `builtin://pipeline/forward_pipeline.asset`. The default SHALL build the shadow-cascade passes, G-Buffer, deferred lighting, skybox, the bloom compute pass, and a GUI overlay pass when the host explicitly enables its overlay. The engine SHALL NOT ship a C++ implementation of the default pipeline.

#### Scenario: The builtin mount registers the pipeline

- **WHEN** `FileSystemDatabase::LoadBuiltinAssets` scans `builtin_assets/`
- **THEN** `pipeline/deferred_pipeline.asset` is registered with its GUID, like every other builtin asset

#### Scenario: The asset loads and compiles as a script

- **WHEN** a host obtains an `AssetRef` for the default pipeline and casts it to `ScriptAsset`
- **THEN** the asset loads, its source is read from the `.luau` sidecar, and its module defining `BuildGraph` compiles

#### Scenario: The graph has the shipped structure

- **WHEN** the default pipeline asset builds its graph
- **THEN** the compiled graph's passes and declared access roles are, in order: the graph's synthetic source pass (buffer access), one shadow-cascade pass per budgeted light (depth attachment + model matrices read), GBuffer (material targets, depth/stencil and model matrices), Deferred Lighting (G-Buffer and shadow-map reads, HDR write), Skybox (depth test and HDR write), and the bloom pass (HDR sampled read, final color storage write)

#### Scenario: No C++ default pipeline exists

- **WHEN** the engine, its apps, its examples and its tests are inspected
- **THEN** no `ComplexRenderGraphBuilder` (or equivalent C++ default-pipeline builder) is declared or defined

### Requirement: Hosts install the default pipeline through one seam

`MainClass::InstallDefaultPipeline()` SHALL resolve and build the builtin asset using Framework's managed ScriptSystem. Missing asset or VM, load, script or compilation errors SHALL log at critical level, return false and preserve the installed graph and present handle. MainClass SHALL own the graph and expose `GetRenderGraph()` and `GetFinalColorAttachmentId()` for borrowed access.

#### Scenario: A host installs the default

- **WHEN** a host calls `InstallDefaultPipeline()` after loading the builtin assets with Framework initialized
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

### Requirement: Framework manages the graph lifetime

Framework SHALL install pipeline scripts directly without a static factory or host VM lifecycle calls. Framework shutdown SHALL retire the installed graph after GPU work is drained and before the world, VM or renderer stops.

#### Scenario: Graph outlives nobody

- **WHEN** PhysicsApp or an example ends with a script graph installed
- **THEN** Framework releases the graph callbacks once while the originating VM is live
- **AND** the host performs no manual script or graph cleanup for the installed pipeline

### Requirement: A pipeline script is configured by the host

Framework SHALL pass the host's linear clear colour (`self.background`), the `MainClass::DiagnosticSkip` flags derived by MainClass (`self.skip`) and the host's explicit GUI overlay decision (`self.gui_overlay`) as script instance fields. The presence of a GUI service alone SHALL NOT enable the overlay.

#### Scenario: Skip bits reach the script

- **WHEN** `MainClass::SetDiagnosticSkip` names the compute passes and the default pipeline is installed
- **THEN** the graph the script builds contains no bloom pass, and Resolve Color writes the final target after Skybox

#### Scenario: The overlay is declared only when the host draws one

- **WHEN** a host that never created a GUI backend (a windowed run with the ImGui backend absent, or a headless run) installs the default pipeline
- **THEN** `self.gui_overlay` is false, the script declares no GUI overlay pass, and the graph is the headless form

#### Scenario: A GUI host gets the overlay pass

- **WHEN** a host states that it draws an ImGui overlay (`SetPipelineGuiOverlay(true)`) and installs the default pipeline
- **THEN** the installed graph declares the GUI overlay pass after bloom, loading and storing the final color target


#### Scenario: The host's clear colour reaches the script

- **WHEN** a host calls `SetPipelineBackgroundColor` before installing a pipeline
- **THEN** the installed graph's lit pass clears the HDR color target with those components
