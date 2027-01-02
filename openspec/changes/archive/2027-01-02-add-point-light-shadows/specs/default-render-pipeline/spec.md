# Spec Delta

## MODIFIED Requirements

### Requirement: The default frame pipeline ships as a builtin script asset

The default SHALL be a builtin `ScriptAsset` at `builtin://pipeline/deferred_pipeline.asset` with a `.luau` extra-data sidecar. Hosts MAY select `builtin://pipeline/forward_pipeline.asset`. The default SHALL build directional cascades, one point shadow pass, G-Buffer, deferred lighting, skybox, compute bloom and a GUI overlay only when the host enables it. The engine SHALL NOT ship a C++ default pipeline.

#### Scenario: The builtin mount registers the pipeline

- **WHEN** `FileSystemDatabase::LoadBuiltinAssets` scans `builtin_assets/`
- **THEN** `pipeline/deferred_pipeline.asset` is registered with its GUID, like every other builtin asset

#### Scenario: The asset loads and compiles as a script

- **WHEN** a host obtains an `AssetRef` for the default pipeline and casts it to `ScriptAsset`
- **THEN** the asset loads, its source is read from the `.luau` sidecar, and its module defining `BuildGraph` compiles

#### Scenario: The graph has the shipped structure

- **WHEN** the default pipeline asset builds its graph
- **THEN** the normal graph starts with the synthetic source pass (buffer access), one shadow-cascade pass per budgeted directional light and a single point shadow pass (each shadow pass writes depth and reads model matrices)
- **AND** GBuffer writes material targets and depth/stencil and reads model matrices without sampling shadows
- **AND** Deferred Lighting reads the G-Buffer and both shadow families and writes HDR, followed by Skybox (depth test and HDR write) and bloom (HDR sampled read and final color storage write)

#### Scenario: No C++ default pipeline exists

- **WHEN** the engine, its apps, its examples and its tests are inspected
- **THEN** no `ComplexRenderGraphBuilder` (or equivalent C++ default-pipeline builder) is declared or defined

#### Scenario: Explicit Forward graph

- **WHEN** the host selects the builtin Forward pipeline with shadows enabled
- **THEN** the same directional and point shadow producers precede Main Lit
- **AND** Main Lit reads model matrices and both shadow families before the existing post-processing and optional overlay

## ADDED Requirements

### Requirement: Point shadow production is stable across frames and views

Builtin graphs and the editor SHALL share one point shadow update per rendered frame across their lighting consumers. Graph construction SHALL be independent of scene light state. Graphs SHALL borrow render-owned storage across light changes and graph rebuilds. With no active point slots there SHALL be no point shadow draws or face clears.

#### Scenario: Lights appear after graph construction

- **WHEN** a graph is built before scene creation commands are flushed and four requesting points later become active
- **THEN** the graph goes from zero point shadow faces to 24 refreshed faces without a rebuild, allocation change or special scene flush
- **AND** the point shadow pass reads current model matrices after their producer

#### Scenario: Editor draws both cameras

- **WHEN** the editor renders Scene and Game with one active shadowed point
- **THEN** both lit passes declare shadow reads and the frame refreshes six point faces total

#### Scenario: Rebuilt graph and empty scene

- **WHEN** the graph is replaced and the last point is removed
- **THEN** the replacement borrows the same storage safely and no stale shadows or point shadow draws remain

### Requirement: Shadow diagnostics preserve direct lighting

Both builtin pipelines SHALL honor the host's shadow pass and draw switches for both shadow families. Skipping shadow passes SHALL omit the producers. Skipping only shadow draws SHALL retain producers that clear active shadow surfaces without drawing geometry. In either mode direct lighting and range attenuation SHALL remain active with full visibility.

#### Scenario: Passes disabled after occlusion

- **WHEN** a scene with directional and point occlusion runs with ShadowPasses disabled through the skip flag
- **THEN** the graph contains no shadow producers and receivers show unoccluded direct lighting without reading old depths

#### Scenario: Draws suppressed while passes remain

- **WHEN** the host sets the ShadowDraws skip flag after a frame with occlusion
- **THEN** both families clear their active surfaces, submit no shadow geometry and produce the same lighting as the pass skip
