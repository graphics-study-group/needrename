## MODIFIED Requirements

### Requirement: Unchanged target families

The naming convention SHALL NOT alter the remaining `EngineDep*` interface targets. The `EngineLib*` OBJECT library family SHALL NOT exist. Reflection targets SHALL be `meta_core`/`meta_rhi`/`meta_asset_core`/`meta_physics`/`meta_render`/`meta_framework`/`meta_editor`; `meta_engine` SHALL NOT exist.

#### Scenario: Auxiliary target names preserved

- **WHEN** the CMake configuration is generated
- **THEN** targets named `EngineLibHeaderInterface`, `EngineDep*`, and `meta_core`/`meta_rhi`/`meta_asset_core`/`meta_physics`/`meta_render`/`meta_framework`/`meta_editor` SHALL exist
- **AND** no target named `EngineLibFramework`, `EngineLibRender`, `EngineLibUserInterface`, or `meta_engine` SHALL exist
