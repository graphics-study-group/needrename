# renderer-shadow-cast-filter Specification

## Purpose

Makes a renderer's shadow-casting flag decide whether that renderer is drawn into shadow maps, so individual objects can opt out of shadow casting instead of every renderer casting unconditionally.

## Requirements

### Requirement: Shadow-cast flag controls shadow map participation

For each shadow family, an otherwise eligible renderer with a compatible material pass SHALL participate exactly when its `m_cast_shadow` flag is true. Exclusion from casting SHALL preserve visible rendering, shadow reception and shadows cast by other renderers. Both builtin PBR and Blinn-Phong materials SHALL support directional and point casting.

#### Scenario: Renderer opted out of shadow casting

- **WHEN** a renderer has `m_cast_shadow` set to false and a shadow-casting light illuminates the scene
- **THEN** that renderer contributes no shadow to any shadow map, while its own lit appearance and other renderers' shadows are unchanged

#### Scenario: Renderer opted in

- **WHEN** an eligible renderer has `m_cast_shadow` set to true and supports both shadow families
- **THEN** it is drawn into the shadow maps of the shadow-casting lights that cover it

#### Scenario: Custom material supports directional shadows only

- **WHEN** an enabled custom material provides only the legacy directional shadow pass
- **THEN** it continues to render normally and cast directional shadows, and point shadow draws skip it safely
- **AND** supplying a compatible point shadow pass enables point casting without changing its directional pass

### Requirement: Default value preserves existing appearance

The default value of the shadow-cast flag SHALL be true, so renderers created programmatically or without an explicit setting continue to cast shadows once the flag becomes effective.

#### Scenario: Newly created renderer casts shadows

- **WHEN** a static mesh component is created without explicitly setting the shadow-cast flag
- **THEN** the renderer casts shadows

#### Scenario: Serialized renderer that stored an explicit false

- **WHEN** a serialized scene stores `m_cast_shadow` as false (written while the flag had no effect)
- **THEN** that renderer no longer casts shadows, and the behaviour change is documented as a migration note for existing content

### Requirement: Point shadow casters use the current rendered pose

Point shadows SHALL use the same frame's model transforms as visible geometry, including GPU-driven parents and local offsets. Point shadow submission SHALL preserve all eligible casters independently of camera visibility and CPU estimates of position. It SHALL require no GPU transform readback.

#### Scenario: An offscreen object casts onto a visible surface

- **WHEN** an enabled caster is outside the camera view and lies between an assigned point and a visible receiver
- **THEN** the receiver shows the caster's shadow

#### Scenario: GPU-driven geometry moves into the light

- **WHEN** an active GPU rigid body carries an offset child mesh into a light while the CPU transform alone would place it elsewhere
- **THEN** the child's point shadow follows the rendered mesh in the same frame, including while the editor is stopped and pose matrices are produced
