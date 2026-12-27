# script-assets Specification

## Purpose

Defines script assets and script components as first-class project assets: the source-only `ScriptAsset` form, the `ScriptComponent` fields and property bag, declared properties with their v1 type set, import integration, inspector behavior with live push, and the v1 deferrals.

## Requirements

### Requirement: ScriptAsset stores source in a sidecar, source-only in v1

`ScriptAsset` SHALL serialize as `%type` `"Engine::ScriptAsset"` (name final from day one) with its human-authored source in a numbered `.luau` extra-data sidecar, and loading in Framework SHALL compile the source through the owning VM. The v1 serialized form SHALL NOT carry a store-mode or bytecode field; a later bytecode mode, if introduced, SHALL be additive so previously saved assets load unchanged.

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

### Requirement: ScriptComponent references the asset and carries a property bag

`ScriptComponent` SHALL expose a reflected asset reference to a `ScriptAsset` and a property bag value, both serialized through the standard scene machinery (component-field keys, handle remapping), with the asset acquired eagerly at component activation.

#### Scenario: Scene save/load round-trip

- **WHEN** a scene holding a script component with tuned property values is saved and loaded
- **THEN** the asset reference restores by GUID and the property values restore through the standard resolver flow, and the instance starts on load

#### Scenario: Eager acquisition at activation

- **WHEN** a script component activates before its asset is loaded
- **THEN** the component acquires (loading if needed) its script asset at activation, in the established eager-acquire pattern

### Requirement: Declared properties carry a v1 type set

A script class SHALL declare its serialized properties with name, type, and default value; instantiation SHALL merge class defaults with stored bag values. The v1 bag type set SHALL cover numbers, strings, booleans, vectors, asset references, object and component handles, and enums stored as strings. Arrays and nested tables are out of scope for v1.

#### Scenario: Defaults merge with stored values

- **WHEN** an instance is created from a bag holding values for a subset of declared properties
- **THEN** declared properties without stored values receive class defaults and stored values override defaults

#### Scenario: Every v1 type round-trips

- **WHEN** a property bag containing each v1 type (including an enum stored as a string) is saved and loaded
- **THEN** every value restores equal to what was saved

#### Scenario: Undeclared runtime fields do not persist

- **WHEN** a script instance writes ordinary instance fields not declared as properties
- **THEN** those values do not appear in the saved scene

### Requirement: The importer handles .luau files

The resource importer SHALL accept `.luau` files, creating a `ScriptAsset` with a generated GUID persisted through the asset database, in the established import path.

#### Scenario: Import a script file

- **WHEN** a `.luau` file is imported into a project
- **THEN** a registered ScriptAsset exists whose sidecar holds the source and whose GUID resolves through the database

### Requirement: The inspector renders declared properties with live push

A registered component inspector SHALL render the declared properties of a script component's bound script, editing values into the bag, and when a live instance exists SHALL additionally push each edit to the running instance. Persistence SHALL happen only through the normal scene-save flow.

#### Scenario: Edit pushes to a live instance

- **WHEN** a property is edited while the instance is running
- **THEN** the running instance observes the new value on its next update without a reload

#### Scenario: No live instance edits the bag only

- **WHEN** a property is edited while no instance is live
- **THEN** the bag value changes and applies at the next instantiation

### Requirement: v1 deferrals are explicit

The v1 asset surface SHALL NOT include a script-asset picker UI (assignment happens through scene data or direct GUID entry) or any hot-reload mechanism (scene reload is the refresh path: release-driven unload, recompile on re-acquire).

#### Scenario: Assignment without a picker

- **WHEN** a scene is authored with a script component whose asset reference GUID points at a registered ScriptAsset
- **THEN** the component binds and runs without any editor picker interaction
