## MODIFIED Requirements

### Requirement: Script components ride the existing component lifecycle
Scene SHALL invoke OnDestroy once before invalidating a live component or its owner on removal and clear.

#### Scenario: Component teardown
- **WHEN** a scripted object is removed
- **THEN** its stop callback can resolve the owner before reference release
