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

### Requirement: The inspector renders declared properties with live push

A registered component inspector SHALL render the declared properties of a script component's bound script, storing overrides in edit mode and changing only the running instance during play. Persistence SHALL happen only through the normal scene-save flow.

#### Scenario: Edit pushes to a live instance

- **WHEN** a property is edited while the instance is running
- **THEN** the running instance observes the new value on its next update without a reload

#### Scenario: No live instance edits the bag only

- **WHEN** a property is edited while no instance is live
- **THEN** the bag value changes and applies at the next instantiation

### Requirement: v1 deferrals are explicit

The v1 asset surface SHALL NOT include a script-asset picker UI (assignment happens through scene data or direct GUID entry) or any hot-reload mechanism (end the VM session and refresh the asset before using new source).

#### Scenario: Assignment without a picker

- **WHEN** a scene is authored with a script component whose asset reference GUID points at a registered ScriptAsset
- **THEN** the component binds and runs without any editor picker interaction
