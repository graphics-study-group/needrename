## MODIFIED Requirements

### Requirement: ScriptAsset stores source in a sidecar, source-only in v1
Framework SHALL own ScriptAsset, importer and AssetRef conversion. Sibling .luau source and .asset metadata SHALL retain a stable GUID across reimport without changing unrelated archive formats.

#### Scenario: Source identity
- **WHEN** a script is reimported
- **THEN** scene references and relative require still select the same asset

#### Scenario: Import and reload round-trip

- **WHEN** a `.luau` file is imported and the resulting asset is reloaded
- **THEN** the source loads from the sidecar and compiles, and the GUID is stable across the round-trip

#### Scenario: Asset loading before host binding
- **WHEN** a tool reads the sidecar without a bound VM
- **THEN** source and GUID are available without executing code
- **AND** Framework resolves declarations in the destination VM before inspection or activation

#### Scenario: Serialized form stays minimal

- **WHEN** a ScriptAsset archive is inspected
- **THEN** it contains the reflected name/GUID keys and the sidecar reference, and no store-mode or compiled-artifact keys
