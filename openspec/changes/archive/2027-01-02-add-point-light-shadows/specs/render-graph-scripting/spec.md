# Spec Delta

## MODIFIED Requirements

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

## ADDED Requirements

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
