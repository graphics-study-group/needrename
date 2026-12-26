## MODIFIED Requirements

### Requirement: Script components ride the existing component lifecycle
Scene SHALL invoke OnDestroy once before invalidating a live component or its owner on removal and clear.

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
