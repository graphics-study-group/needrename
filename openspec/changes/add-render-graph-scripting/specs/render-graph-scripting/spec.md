## Purpose

Defines script-authored render pipelines: the high-level declaration and command surface exposed to pipeline scripts, whole-graph ownership with atomic installation, per-level pipeline selection, pass-callback execution and error containment, and the acceptance criteria for porting the engine's default pipeline to a script.

## ADDED Requirements

### Requirement: The facade exposes declaration and high-level commands only

Pipeline scripts SHALL author graphs through a facade covering: requesting transient textures (fixed and window-relative resizable forms), requesting transient buffers, importing external resources with a declared previous access, and declaring passes (name, affinity, per-resource access roles, color/depth attachments with load/store/clear). Pass execute callbacks SHALL receive a command-recording table exposing high-level commands (renderer-list drawing by material tag, single-mesh drawing, color blit, skybox and GUI composition one-liners, string-keyed compute dispatch). The facade SHALL NOT expose barrier placement, descriptor-set manipulation, frame lifecycle (acquire/submit/present), or present-access authoring to scripts.

#### Scenario: Script builds a multi-pass graph

- **WHEN** a pipeline script declares a transient color texture, a transient buffer, and two passes (a graphics pass writing the texture, a compute pass reading the texture and writing the buffer)
- **THEN** the compiled graph orders the passes, materializes the transient resources, and records cleanly with no barrier or descriptor APIs touched by the script

#### Scenario: Red-line surface is absent

- **WHEN** the facade's bound surface is enumerated
- **THEN** no barrier, descriptor-set, frame-lifecycle, or present-access entry point exists for scripts

### Requirement: A pipeline script owns the whole frame graph with atomic installation

A pipeline script SHALL build one complete frame graph and install it through the existing render-graph installation seam. Installation SHALL be atomic: a graph is swapped in only after its script build and compilation succeed; a failed build SHALL keep the previously installed graph and report at critical level. The present texture's last access SHALL be derived by the engine from the compiled graph, never authored by the script.

#### Scenario: Failed build keeps the old graph

- **WHEN** a pipeline script throws during graph construction
- **THEN** the previously installed graph keeps rendering, the failure is reported at critical level, and the frame loop continues

#### Scenario: Last access is engine-derived

- **WHEN** a script-built graph whose final pass writes the present attachment by compute is installed
- **THEN** the frame completion receives the present access derived from the compiled graph's last writer, with no script authoring involved

### Requirement: Levels select their pipeline script

`LevelAsset` SHALL carry an optional pipeline-script asset reference. A level carrying the reference SHALL have that script's graph installed when loaded; a level without it SHALL leave the frame to the host, which installs the engine's default pipeline (itself a builtin script asset — see the `builtin-default-pipeline` change).

#### Scenario: Script pipeline on load

- **WHEN** a level declaring a pipeline script loads
- **THEN** the script-built graph is installed and renders the level

#### Scenario: Absent reference leaves the host in charge

- **WHEN** a level without a pipeline-script reference loads
- **THEN** nothing is installed by the level, `MainClass::HasRenderGraph()` is false, and the host installs its own pipeline (the engine default, or its own graph)

### Requirement: Pass callbacks run per frame with contained errors

Each script pass callback SHALL be invoked once per frame per pass while its graph is installed. A callback error during command recording SHALL keep the partially recorded frame (the loop submits what is recorded), report the error, and disable that pass for subsequent frames; other passes and the loop continue.

#### Scenario: Recording-time error keeps a partial frame

- **WHEN** a pass callback throws mid-recording
- **THEN** the frame loop submits the recorded portion, the error is reported, and that pass stops executing on subsequent frames while others continue

### Requirement: The default pipeline ports to a script with defined acceptance

The engine's default pipeline (shadow-cascade passes sharing a reusable script module, main lit pass, bloom compute pass, optional GUI overlay pass, diagnostic-skip toggles) SHALL be ported to a shipped pipeline script. Acceptance SHALL require all of: a feature-parity checklist (every pass and toggle present), a clean Vulkan validation run including resize, a structural equivalence assertion (the script-built compiled graph's pass names and declared accesses match the C++ default builder's), and a recorded manual A/B comparison. Pixel-identity is explicitly not required. The C++ default builder SHALL stay in place during this change as the fallback and carry deprecation notes; its removal, which makes the script the only default, is the follow-up change `builtin-default-pipeline`.

#### Scenario: Pilot feature parity

- **WHEN** the shipped pipeline script's graph is compared pass-by-pass against the C++ default builder's
- **THEN** every pass family (shadow cascades, main lit, bloom, GUI overlay) and every diagnostic toggle is present in both

#### Scenario: Structural equivalence is asserted

- **WHEN** both graphs are compiled and their pass lists (names and declared accesses) are compared programmatically
- **THEN** the comparison passes as an automated test

#### Scenario: Validation stays clean under resize

- **WHEN** the script pipeline renders across a window resize
- **THEN** Vulkan validation layers report no synchronization errors and no rebuild occurs (resizable textures adapt by the existing mechanism)

### Requirement: Shipped pipeline scripts are statically checked in CI

A ctest SHALL run the engine's `luau-analyze` host tool over the shipped pipeline scripts with the engine declarations, failing on type errors.

#### Scenario: Analyze test is green

- **WHEN** the test suite runs on a native preset
- **THEN** the pipeline-script analysis test passes, proving scripts type-check against the facade and registry declarations
