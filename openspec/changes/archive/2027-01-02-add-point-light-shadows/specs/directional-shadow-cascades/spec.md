# Spec Delta

## MODIFIED Requirements

### Requirement: Shadow-casting light budget

At most one directional light SHALL cast cascaded shadows in a frame. The earliest created directional component with `m_cast_shadow` set SHALL hold this role regardless of color or intensity. Other flagged directionals SHALL produce a warning and join the additional light list without shadows. Unflagged directionals retain their existing behavior. Point shadow allocation SHALL be independent of this role.

#### Scenario: More lights than the budget

- **WHEN** a scene contains more than one shadow-casting-flagged directional light (for example a hand-edited scene file)
- **THEN** exactly one (the earliest created) casts shadows, every other admitted flagged directional still lights the scene without dynamic shadows, and a warning names the lights that did not get the role

#### Scenario: Exactly one flagged light

- **WHEN** a scene contains exactly one shadow-casting-flagged directional light
- **THEN** that light casts shadows, with no assertion failure or out-of-range write

#### Scenario: The role holder is removed

- **WHEN** the light holding the shadow-caster role is removed from the scene while another flagged directional light exists
- **THEN** the remaining flagged light casts shadows from the next frame, with no storage reallocation and no render-graph rebuild

#### Scenario: Shadow ownership does not follow brightness

- **WHEN** two flagged directional lights exist and the non-holder's colour intensity is raised above the holder's
- **THEN** the holder keeps casting shadows and the non-holder stays reported with a warning

#### Scenario: Point and spot lights are unaffected

- **WHEN** a directional light gains or loses the cascade role in a scene with admitted points and spots
- **THEN** the directional role consumes no point shadow slots and spot lights remain unsupported
- **AND** point and spot shadow flags have no effect on directional selection

### Requirement: Light component configuration fields

`LightComponent` SHALL carry serialized `m_shadow_distance` (default 100) and `m_cascade_count` (default 4) fields. Only the current directional holder SHALL apply these settings. Point lights SHALL use their own range. Spot light behavior is unchanged.

#### Scenario: Defaults round-trip through serialization

- **WHEN** a shadow-casting directional light component is serialized and loaded without explicit shadow fields
- **THEN** it renders with a shadow distance of 100 and four cascades

#### Scenario: Point and spot lights are unaffected

- **WHEN** the stored cascade count or shadow distance changes on a point or spot light
- **THEN** point lighting and point shadow coverage stay unchanged and the spot remains unsupported

### Requirement: Shadow map storage is a fixed render-owned budget

The render system SHALL allocate one shadow map array with `MAX_SHADOW_CASCADES` layers per supported directional shadow slot at scene data creation. Graphs SHALL only borrow this storage. Allocation and availability SHALL be independent of light state and command-queue flushes. Rebuilding the graph SHALL NOT invalidate, reallocate or re-register the storage.

#### Scenario: Render graph built before the scene queue is flushed

- **WHEN** a project level is loaded and the render graph is built immediately afterwards, without flushing the scene's command queue
- **THEN** the level's shadow-casting directional light casts shadows normally on the first rendered frames, and project loading performs no queue flush for the sake of shadow storage

#### Scenario: Render graph rebuilt mid-run

- **WHEN** the render graph is destroyed and rebuilt (for example on scene commit) and frames continue to render
- **THEN** shadow rendering continues against the render system's own storage with no re-registration step, no crash and no validation error

#### Scenario: Lights come and go at runtime

- **WHEN** shadow-casting-flagged directional lights are added to or removed from the scene at any time after the render system is created
- **THEN** shadow casting starts or stops on the next frame for the current role holder, with no storage allocation change and no render-graph rebuild
