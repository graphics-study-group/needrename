## ADDED Requirements

### Requirement: Script sources and component properties follow their owning modules

`ScriptAsset` and its source data SHALL live under `engine/Script/`. Framework SHALL own the importer, component property bag, handle-valued defaults and inspector-facing declaration conversion. AssetCore SHALL remain independent of both.

#### Scenario: Script asset paths resolve

- **WHEN** any file includes the script source asset header (e.g. `Script/Asset/ScriptAsset.h`)
- **THEN** the include resolves and the project builds

#### Scenario: Asset core stays untouched by script assets

- **WHEN** the script asset module is built
- **THEN** `engine/Asset/` sources include no script-module headers and the asset-core dependency boundary is preserved

#### Scenario: The source header is independently usable
- **WHEN** an SDK tool includes `Script/Asset/ScriptAsset.h` and the public script value headers
- **THEN** no Framework handle or component header is required
- **AND** existing archives keep their `Engine::ScriptAsset`, `Engine::ScriptComponent` and property bag identities
