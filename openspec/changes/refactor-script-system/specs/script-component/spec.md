## MODIFIED Requirements

### Requirement: Script components ride the existing component lifecycle
Framework SHALL prepare instances during Awake or BeginPlay, dispatch OnStart at deferred Init and OnUpdate on active Tick in component order. Scene SHALL invoke OnDestroy once before invalidating a live component or its owner on removal and clear.

#### Scenario: Component teardown
- **WHEN** a scripted object is removed
- **THEN** its stop callback can resolve the owner before reference release

#### Scenario: Lifecycle mapping end to end

- **WHEN** a scene containing a script component is loaded, stepped for frames, then unloaded
- **THEN** the script instance receives start once, update once per frame in component order, and stop at destruction

#### Scenario: Editor stepping gates updates

- **WHEN** a host renders without stepping the scene (editor before play)
- **THEN** script update callbacks do not run, matching engine components' tick behavior

#### Scenario: Manual-loop hosts need no new calls

- **WHEN** a host that manually drives the existing tick queue (the physics app pattern) runs script components
- **THEN** script update callbacks run with no additional host-side calls

## REMOVED Requirements

### Requirement: C++ invokes scripts by class name
**Reason**: Class names are mutable display labels with no unique instance identity.
**Migration**: Call the target component through ScriptEnvironment::CallPublic.

## ADDED Requirements

### Requirement: Native callers use explicit component identity
C++ SHALL be able to call an exposed function on one running component. Calls to other VM instances and private members SHALL fail.

#### Scenario: Invoke one component
- **WHEN** two components use the same asset and a host passes the first component to CallPublic
- **THEN** only the first instance receives the supplied arguments
