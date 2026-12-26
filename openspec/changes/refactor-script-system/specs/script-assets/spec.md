## MODIFIED Requirements

### Requirement: ScriptAsset stores source in a sidecar, source-only in v1
Framework SHALL own ScriptAsset, importer and AssetRef conversion. Sibling .luau source and .asset metadata SHALL retain a stable GUID across reimport without changing unrelated archive formats.

#### Scenario: Source identity
- **WHEN** a script is reimported
- **THEN** scene references and relative require still select the same asset
