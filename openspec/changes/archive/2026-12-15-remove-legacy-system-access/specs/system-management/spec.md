## REMOVED Requirements

### Requirement: Compatibility getters share the same systems

**Reason**: Shared ownership extends lifetimes beyond shutdown.
**Migration**: Use MainClass::GetSystem<T>() or TryGetSystem<T>() before retirement.

## ADDED Requirements

### Requirement: Exclusive system ownership

SystemManager SHALL exclusively own each registered instance and destroy it during reverse retirement. MainClass SHALL provide only borrowed typed access to managed services and SHALL remove all dedicated shared service getters.

#### Scenario: Host shuts down
- **WHEN** the host shuts down after querying a registered service
- **THEN** the concrete object is destroyed once before shutdown returns and optional lookup returns null

#### Scenario: Headless host
- **WHEN** a headless host requests optional window, input or GUI access
- **THEN** each lookup returns null
