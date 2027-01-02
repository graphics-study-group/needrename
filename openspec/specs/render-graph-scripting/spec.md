# render-graph-scripting Specification

## Purpose

Defines script-authored render pipelines: the high-level declaration and command surface exposed to pipeline scripts, whole-graph ownership with atomic installation, per-level pipeline selection, pass-callback execution and error containment, and the acceptance criteria for porting the engine's default pipeline to a script.

## Requirements

### Requirement: The facade exposes declaration and high-level commands only

Framework SHALL expose transient textures with fixed or relative sizing, transient buffers, external imports with prior access, and passes with affinity, access roles, attachments and load/store actions. Scripts SHALL have no barrier, descriptor management, frame lifecycle or present-access APIs.

#### Scenario: Commands available during pass recording
- **WHEN** a script records a pass
- **THEN** it receives renderer-list drawing by tag, single-mesh drawing, blit, skybox, GUI composition and compute dispatch with string keys

#### Scenario: Script builds a multi-pass graph

- **WHEN** a pipeline script declares a transient color texture, a transient buffer, and two passes (a graphics pass writing the texture, a compute pass reading the texture and writing the buffer)
- **THEN** the compiled graph orders the passes, materializes the transient resources, and records cleanly with no barrier or descriptor APIs touched by the script

#### Scenario: Red-line surface is absent

- **WHEN** the facade's bound surface is enumerated
- **THEN** no barrier, descriptor-set, frame-lifecycle, or present-access entry point exists for scripts

### Requirement: Framework owns pipeline bindings

Framework SHALL use its managed ScriptSystem for pipeline builds and callbacks. Graphs SHALL retain callbacks from their originating VM until retirement. No pass SHALL consult a process-wide VM or require an active GameObject.

#### Scenario: Replacing a pipeline
- **WHEN** an installed graph is replaced and retired
- **THEN** its callback references are released once while the VM is alive and only the new graph records subsequent frames
- **AND** a failed candidate releases its own references without invalidating the installed graph

### Requirement: A pipeline script owns the whole frame graph with atomic installation

A pipeline script SHALL build one complete frame graph and install it through the existing render-graph installation seam. Installation SHALL be atomic: a graph is swapped in only after its script build and compilation succeed; a failed build SHALL keep the previously installed graph and report at critical level. The present texture's last access SHALL be derived by the engine from the compiled graph, never authored by the script.

#### Scenario: Failed build keeps the old graph

- **WHEN** a pipeline script throws during graph construction
- **THEN** the previously installed graph keeps rendering, the failure is reported at critical level, and the frame loop continues

#### Scenario: Last access is engine-derived

- **WHEN** a script-built graph whose final pass writes the present attachment by compute is installed
- **THEN** the frame completion receives the present access derived from the compiled graph's last writer, with no script authoring involved

### Requirement: Levels select their pipeline script

`LevelAsset` SHALL carry an optional pipeline-script asset reference. A level carrying the reference SHALL have that script's graph installed when loaded; a level without it SHALL leave the frame to the host for explicit installation.

#### Scenario: Script pipeline on load

- **WHEN** a level declaring a pipeline script loads
- **THEN** the script-built graph is installed and renders the level

#### Scenario: Absent reference leaves the host in charge

- **WHEN** a level without a pipeline-script reference loads into a host with no graph
- **THEN** nothing is installed by the level, `MainClass::HasRenderGraph()` is false, and the host installs its own pipeline (the engine default, or its own graph)

### Requirement: Pass callbacks run per frame with contained errors

Each script pass callback SHALL be invoked once per frame per pass while its graph is installed. A callback error during command recording SHALL keep the partially recorded frame (the loop submits what is recorded), report the error, and disable that pass for subsequent frames; other passes and the loop continue.

#### Scenario: Recording-time error keeps a partial frame

- **WHEN** a pass callback throws mid-recording
- **THEN** the frame loop submits the recorded portion, the error is reported, and that pass stops executing on subsequent frames while others continue

### Requirement: The default pipeline ports to a script with defined acceptance

The shipped Forward script SHALL preserve the recorded C++ baseline for unchanged pass families, diagnostic switches, names and accesses. Its structural reference SHALL include the point shadow producer and its sampled read in Main Lit. Both builtin scripts SHALL have automated structural checks, a feature checklist, recorded visual comparisons and Vulkan validation across resize. Exact pixel identity is unnecessary.

#### Scenario: Visual comparison is recorded
- **WHEN** the same baseline scene and camera run with the original C++ default and the current Forward script
- **THEN** the record identifies both revisions and settings, captures both results and explains visible differences

#### Scenario: Pilot feature parity

- **WHEN** the Forward script's graph is compared pass-by-pass against the original C++ default builder's
- **THEN** every original pass family (shadow cascades, main lit, bloom, GUI overlay) and every diagnostic toggle is present in both, with point shadows covered by the extended reference

#### Scenario: Structural equivalence is asserted

- **WHEN** the compiled Forward and Deferred pass lists are checked against their respective expected names and declared accesses including point shadows
- **THEN** the comparison passes as an automated test

#### Scenario: Validation stays clean under resize

- **WHEN** either builtin pipeline renders across a window resize
- **THEN** Vulkan validation layers report no synchronization errors and no rebuild occurs (resizable textures adapt by the existing mechanism)

### Requirement: Shipped pipeline scripts are statically checked in CI

A ctest SHALL run the engine's `luau-analyze` host tool over the shipped pipeline scripts with the engine declarations, failing on type errors.

#### Scenario: Analyze test is green

- **WHEN** the test suite runs on a native preset
- **THEN** the pipeline-script analysis test passes, proving scripts type-check against the facade and registry declarations

### Requirement: Scripts can schedule both shadow families together

After importing model matrices, a script SHALL be able to schedule directional and point shadow producers together with `AddSceneShadowPasses` and receive their sampled image handles in directional then point order. The operation SHALL honor pass and draw options. Existing directional-only operations SHALL remain available. Conflicting schedules for the same storage SHALL fail graph construction without replacing the installed graph.

#### Scenario: Combined shadow declaration

- **WHEN** a script requests scene shadows and declares the returned images as sampled by a lighting pass
- **THEN** each shadow resource has one import and an ordered producer before that pass, with no script-managed synchronization or descriptors

#### Scenario: Conflicting declarations

- **WHEN** a candidate schedules scene shadows twice or schedules the same directional producer through both entry points
- **THEN** graph construction fails with an actionable diagnostic and the installed graph keeps rendering

### Requirement: Sampling follows each pass declaration

A mesh or fullscreen lighting pass SHALL receive real shadows only for families it declares as sampled with valid current producers. An unavailable family SHALL contribute full visibility even if another pass or a previous graph used it. Recording a shadow producer SHALL never bind its writable depth as a sampled scene image.

#### Scenario: Legacy script after a fully shadowed scene

- **WHEN** a directional-only script replaces a combined graph with four assigned point slots
- **THEN** directional shadows continue, all four points illuminate without occlusion and no stale or out-of-range shadow reads occur

#### Scenario: Different consumers in one graph

- **WHEN** one pass declares both families and a second declares only directional shadows
- **THEN** only the first receives point occlusion regardless of recording order, including when one draw is fullscreen and the other is a mesh
