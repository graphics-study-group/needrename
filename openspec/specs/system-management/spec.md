# system-management Specification

## Purpose

Define how Framework registers typed systems and keeps their dependencies available through startup, rollback and shutdown.

## Requirements

### Requirement: Typed access belongs to one manager

Each manager SHALL accept one live registration per public type, construct with caller-supplied arguments and return borrowed access. `Create<T>` and `Get<T>` SHALL return the same object. A duplicate SHALL fail before construction without replacing the original. A system needs no common base or frame interface.

#### Scenario: A consumer queries a system created in another library
- **WHEN** Framework registers a system and a linked consumer calls `Get<T>`, `Contains<T>` and `TryGet<T>` using its public type
- **THEN** both accessors identify the registered object and membership is true
- **AND** another manager starts with no such registration

#### Scenario: Missing or duplicate registration
- **WHEN** a type is absent
- **THEN** `TryGet<T>` returns null, `Contains<T>` is false and `Get<T>` reports a logic error
- **WHEN** a caller requests creation twice under that type
- **THEN** the second request reports a logic error and the first instance remains accessible

### Requirement: Startup is reversible

A manager SHALL expose only completed registrations. If startup fails, Framework SHALL stop and release completed systems once in reverse order, clear any runtime registrations it published and propagate the startup failure.

#### Scenario: Failure after a dependency has started
- **WHEN** A and B succeed and C throws during construction
- **THEN** C never becomes visible, B stops before A and no registration survives
- **AND** the original failure reaches the host

#### Scenario: Failure during post-construction setup
- **WHEN** a registered system fails during its initialization step
- **THEN** Framework releases that partially initialized system safely before its earlier dependencies

### Requirement: Shutdown preserves earlier dependencies

Shutdown SHALL reject new registrations, stop systems in reverse registration order and retire each entry after its stop work. Earlier dependencies SHALL be queryable during that work. Repeated shutdown SHALL have no additional effect.

#### Scenario: A dependent unregisters
- **WHEN** B was created after A and shutdown begins
- **THEN** B can use A while stopping, A cannot find B when A stops and both lookups fail after shutdown
- **AND** creating another system during shutdown fails

### Requirement: Exclusive system ownership

SystemManager SHALL exclusively own each registered instance and destroy it during reverse retirement. MainClass SHALL provide only borrowed typed access to managed services and SHALL remove all dedicated shared service getters.

#### Scenario: Host shuts down
- **WHEN** the host shuts down after querying a registered service
- **THEN** the concrete object is destroyed once before shutdown returns and optional lookup returns null

#### Scenario: Headless host
- **WHEN** a headless host requests optional window, input or GUI access
- **THEN** each lookup returns null
