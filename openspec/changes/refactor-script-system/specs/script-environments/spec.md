## ADDED Requirements

### Requirement: Source identity
Framework SHALL own ScriptAsset, importer and AssetRef conversion. Sibling .luau source and .asset metadata SHALL retain a stable GUID across reimport without changing unrelated archive formats.

#### Scenario: Source identity contract
- **WHEN** a script is reimported
- **THEN** scene references and relative require still select the same asset

### Requirement: Component teardown
Scene SHALL invoke OnDestroy once before invalidating a live component or its owner on removal and clear.

#### Scenario: Component teardown contract
- **WHEN** a scripted object is removed
- **THEN** its stop callback can resolve the owner before reference release

### Requirement: Runtime isolation
EngineScript SHALL own the Luau C API, typed VM-bound RAII references, structured errors, protected invocation and a canonical loader for non-nil exports. Framework SHALL manage serial Game, Pipeline and restricted Editor VMs with independent caches.

#### Scenario: Runtime isolation contract
- **WHEN** a game session is restarted
- **THEN** old references expire while installed pipeline callbacks remain callable

### Requirement: Graph ownership
Graph callbacks SHALL retain their originating VM functions. Builder and command proxies SHALL expire after each invocation.

#### Scenario: Graph ownership contract
- **WHEN** a script stores a command for a later frame
- **THEN** access fails safely and only the offending callback is disabled

### Requirement: Game sessions
Framework SHALL prepare independent instances without mutating exports, dispatch start and update through existing events and stop once even after failed startup. Editor inspection SHALL run no lifecycle callback.

#### Scenario: Game sessions contract
- **WHEN** play stops and restarts
- **THEN** the new instance starts with defaults plus validated overrides

### Requirement: Public access
GetScript SHALL use module identity, reject ambiguous matches and expose only Public through valid handles. Ready siblings may be found but only running targets may be invoked.

#### Scenario: Public access contract
- **WHEN** a caller invokes a private method or a method before startup
- **THEN** the call fails without forcing initialization

### Requirement: Property editing
Inspector SHALL edit scene overrides outside play and live fields during play. Declarations SHALL be deterministic and independent of world state.

#### Scenario: Property editing contract
- **WHEN** a field changes during play
- **THEN** the saved scene retains its previous override

### Requirement: Native API
AnnoRefl SHALL describe named properties and methods with opt-in script visibility, Doxygen fallback and NoScript exclusion. Generated and custom bindings SHALL share API descriptions and conversions.

#### Scenario: Native API contract
- **WHEN** a script reads transform.position
- **THEN** the original getter supplies a value and assignment invokes its setter

### Requirement: Host generation
A parser extension SHALL generate per-module binding fragments and Luau declarations consumed by the host. Built-in modules SHALL be embedded from checked sources.

#### Scenario: Host generation contract
- **WHEN** a host selects bindings
- **THEN** its manifest and offline declarations match installed APIs

### Requirement: Typed authoring
Script.Behaviour and Script.Expose SHALL infer configuration and public interfaces. Offline analysis SHALL resolve relative, engine, builtin and project modules.

#### Scenario: Typed authoring contract
- **WHEN** shipped scripts are checked in strict mode
- **THEN** private access, invalid types and readonly writes are diagnosed
