# component-system-access Specification

## Purpose

Give components typed access to the systems of their scene while preserving component construction and saved scene data.

## Requirements

### Requirement: Scene-scoped system access

A world SHALL supply its manager to every scene it creates. A component's `GetSystem<T>()` and `TryGetSystem<T>()` SHALL use its existing scene association and follow the manager's required and optional lookup semantics. Component access SHALL require neither a singleton lookup nor per-component system fields.

#### Scenario: Main and temporary scenes
- **WHEN** components in the main scene and an import scene request a registered service
- **THEN** both resolve the service of their owning world
- **AND** lookup alone does not enable rendering or physics in an import scene

#### Scenario: Headless optional services
- **WHEN** a component requests optional input, window or GUI access in a headless run
- **THEN** optional lookup returns null and creates no system

#### Scenario: Component teardown
- **WHEN** a renderer component is destroyed as part of world shutdown
- **THEN** its scene can still resolve the renderer for unregistration

### Requirement: Runtime context stays out of scene data

Component creation SHALL keep the existing parent-based constructor and reflection creation path. Saving and loading SHALL preserve type names, field keys and handle remapping without storing system pointers, type keys or manager state.

#### Scenario: Existing scene loaded through reflection
- **WHEN** a saved scene is added to a destination scene and its queued creations are flushed
- **THEN** reflected components can resolve the destination's systems at activation without a separate binding pass
- **AND** saving again adds no context fields
