# Point Lighting Specification

## Purpose

Give scenes predictable local illumination and up to four dynamic omnidirectional shadows, with consistent results across the builtin rendering paths.

## Requirements

### Requirement: Point range is part of scene content

A point light SHALL have a serialized range in world units. The default SHALL be 10. Loading an older light SHALL preserve its color, intensity and shadow flag. Changing light type SHALL preserve the stored range and directional settings.

#### Scenario: Old flagged point becomes visible

- **WHEN** a scene loads an admitted point with a shadow request and no range field
- **THEN** the point illuminates within 10 world units using its authored color and intensity and participates in shadow selection

#### Scenario: Settings survive editing and reloading

- **WHEN** a point with a range of 7 is changed to directional, saved, reloaded and changed back
- **THEN** its range is still 7 and its directional settings are preserved

### Requirement: Invalid point inputs are contained

An invalid position or a non-finite or non-positive range SHALL exclude a point from both budgets for that frame. Finite positive ranges SHALL be clamped to [0.01, 10000] world units for rendering. The engine SHALL report exclusion or clamping once per affected light on entering that state.

#### Scenario: Invalid lights precede valid lights

- **WHEN** points with zero, negative or non-finite ranges or non-finite coordinates precede four valid requesting points across successive frames
- **THEN** the invalid points consume no entries, all four valid points receive shadows and the diagnostics do not repeat every frame

#### Scenario: Finite extremes and recovery

- **WHEN** positive ranges of 0.001 and 20000 are used and a previously invalid point is corrected
- **THEN** the first two effective ranges are 0.01 and 10000 and the corrected point is eligible on the next frame

### Requirement: Point lighting falls smoothly to zero

For effective range R and distance d, the incident strength multiplier SHALL be `(1 - (d/R)^4)^2 / max(d², 0.01)` inside the range. It SHALL be zero for `d² <= 1e-12` or `d >= R`. This rule SHALL apply with or without a shadow allocation. The range SHALL also bound the light's dynamic shadow coverage.

#### Scenario: Reference distances

- **WHEN** an unobstructed point with range 10 is evaluated at distances 1, 2, 5, 10 and 11
- **THEN** its multipliers are 0.9998, 0.2492, 0.0352, 0 and 0 within 0.0001
- **AND** moving a receiver across the range boundary produces no abrupt brightness step

#### Scenario: A receiver coincides with the source

- **WHEN** a receiver lies at the point's position or very close to it
- **THEN** the contribution is zero at coincidence, the distance multiplier never exceeds 100 and lighting remains finite

### Requirement: Four point shadows share the existing additional light list

After reserving the directional shadow role, the scene SHALL admit the first 16 valid additional directional and point lights in component creation order. Each point SHALL occupy one entry. The first four admitted points requesting shadows with valid projections SHALL receive them in that order. Other admitted points SHALL retain their full distance-attenuated direct lighting without shadows. Exclusions and shadow overflow SHALL be reported distinctly on state changes.

#### Scenario: A fifth request still illuminates

- **WHEN** five eligible points request shadows alongside a shadow-casting directional light
- **THEN** the first four points cast shadows and the fifth contributes unshadowed direct light exactly once
- **AND** the directional light keeps its cascades and the fifth point is identified as exceeding the point shadow limit

#### Scenario: Additional light limit takes precedence

- **WHEN** 16 additional lights including unflagged or demoted directionals precede a requesting point
- **THEN** that point consumes no shadow slot and contributes no light even if a slot is free
- **AND** the diagnostic identifies the additional light limit

#### Scenario: A rejected projection leaves the slot available

- **WHEN** a valid admitted point cannot produce finite shadow projections
- **THEN** it retains unshadowed lighting, its failure is reported and the next eligible request can receive the slot

#### Scenario: Assignments track the current scene

- **WHEN** brightness or the active camera changes while five points request shadows
- **THEN** assignment stays unchanged
- **WHEN** a holder is removed, stops requesting shadows or changes type
- **THEN** the earliest eligible waiting point takes the available slot on the next frame without a graph rebuild
- **AND** replacing the scene leaves no assignments or warnings from the previous scene

### Requirement: Dynamic point shadows cover every direction

Each allocated point SHALL update all six directions every rendered frame with point shadows enabled, including frames with stationary lights. Coverage SHALL follow the point's world position and effective range independently of camera pose, light rotation and scale. Empty directions SHALL contain no previous occlusion.

#### Scenario: Moving through face boundaries

- **WHEN** a blocker moves around a point across the six axes, a diagonal face boundary and a three-face corner
- **THEN** the corresponding receiver is shadowed in each direction with no persistent bright gap at the transitions

#### Scenario: An empty face replaces an occupied one

- **WHEN** the last blocker moves away, a light moves or changes range, or a slot is reassigned
- **THEN** the next frame shows only the new occlusion and coverage, including for a stationary receiver

#### Scenario: Both editor views observe the same scene

- **WHEN** Scene and Game cameras view the same illuminated receiver from different positions
- **THEN** both views use the same point assignments and world-space shadow placement for that frame

### Requirement: Lighting paths agree and isolate each light

Builtin Forward and Deferred SHALL use the same point directions, attenuation and visibility for PBR and Blinn-Phong on Vulkan and WebGPU. Occlusion SHALL modulate only the affected point's diffuse and specular direct terms. Surface geometry SHALL determine shadow bias independently of normal mapping.

#### Scenario: Occlusion is local to a single contribution

- **WHEN** a red point is occluded while a green point and a directional light remain visible
- **THEN** the red point's diffuse and specular terms decrease while the other lights, ambient and emissive contributions remain unchanged

#### Scenario: Camera translation and normal mapping

- **WHEN** matched cameras including a nonzero camera slot render a normal-mapped receiver with each builtin lighting model in both pipelines
- **THEN** for ordinary placements with the point source clear of the receiver surface, the pipelines agree on lit and shadowed regions and distance falloff within the recorded image tolerance on each backend
- **AND** translating the camera preserves world-space point direction and occlusion at a fixed receiver
