## REMOVED Requirements

### Requirement: The reflection proxy exposes every registered type
**Reason**: Reflection includes members intended solely for serialization or tooling.
**Migration**: Opt in script-visible types and individual members through AnnoRefl annotations.

## ADDED Requirements

### Requirement: Framework exposes selected members
Only approved properties and methods SHALL be visible to gameplay scripts. Proxies SHALL resolve handles again on every access and reject writes to read-only properties.

#### Scenario: Property read and write through the proxy

- **WHEN** a script reads and writes a reflected member on a live component
- **THEN** the values round-trip through the engine type and the engine observes the write

#### Scenario: Stale handle is inert

- **WHEN** a script accesses a proxy whose underlying object has been destroyed or whose scene is gone
- **THEN** the access yields the dead-object result without crashing the VM

#### Scenario: Method call with dynamic arguments

- **WHEN** a script calls a reflected method with argument values
- **THEN** the call resolves an overload by name and argument count, coerces each argument per the method's registered parameter types, and returns the result

#### Scenario: Conversion respects the reflected type
- **WHEN** a host exposes overloaded methods and a const field
- **THEN** method selection uses name and argument count, arguments use the selected parameter metadata and a write to the const field is rejected
- **AND** a by-value result remains valid after the call
