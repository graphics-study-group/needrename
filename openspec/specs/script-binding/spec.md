# script-binding Specification

## Purpose

Define how hosts expose reflected values and custom functions to a script VM while retaining control over object lifetimes.

## Requirements

### Requirement: Hosts extend the VM before sandboxing

A host SHALL be able to register functions, object resolvers and preload modules on a specific VM before its globals are frozen. Scripts SHALL receive only the approved standard library subset and registered APIs. Binding data SHALL remain valid for the lifetime of the associated references.

#### Scenario: Independent host functions
- **WHEN** a tool registers a function and a reflected value type without any scene bindings
- **THEN** a script can call the function and read that type without any Framework symbols
- **AND** the script cannot replace the frozen host globals or access the OS or debug libraries

### Requirement: The reflection proxy exposes every registered type

Scripts SHALL reach all types in the host reflection registry through a generic proxy: property reads and writes dispatch through per-access member metadata cached at metatable construction (no per-access registry lookup), every object access re-resolves the stored handle value and yields a dead-object result for stale handles, and writes through const-typed members are rejected.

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
