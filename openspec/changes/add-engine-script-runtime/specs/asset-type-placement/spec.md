## ADDED Requirements

### Requirement: Script-domain asset types live under engine/Script/

Script-domain asset types (the script asset and script-specific asset support) SHALL be located under `engine/Script/` (e.g. `engine/Script/Asset/ScriptAsset.h`), keeping asset core dependency-free and render/framework placement rules unchanged.

#### Scenario: Script asset paths resolve

- **WHEN** any file includes a script-domain asset header (e.g. `Script/Asset/ScriptAsset.h`)
- **THEN** the include resolves and the project builds

#### Scenario: Asset core stays untouched by script assets

- **WHEN** the script asset module is built
- **THEN** `engine/Asset/` sources include no script-module headers and the asset-core dependency boundary is preserved
