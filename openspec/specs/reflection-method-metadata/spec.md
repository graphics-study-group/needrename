# reflection-method-metadata Specification

## Purpose

Gives the runtime reflection registry enumerable per-method type metadata, so dynamic callers (script bindings, offline tools, editors) can discover a type's methods and dispatch them with dynamically-typed arguments without compile-time knowledge of their signatures.

## Requirements

### Requirement: Methods carry parameter type metadata

Every registered method SHALL expose an ordered list of its declared parameter types as registry types, alongside its return type and constness. Parameter types SHALL be resolved through the same registry used for fields and return types.

#### Scenario: Registration emits parameter types
- **WHEN** a reflected class method with parameters is registered
- **THEN** the registry entry for that method reports one parameter type per declared parameter, in declaration order

#### Scenario: Parameterless method reports an empty list
- **WHEN** a registered method takes no parameters
- **THEN** its parameter type list is empty and its return type and constness are still reported

### Requirement: Types expose method enumeration

A registered type SHALL expose its methods — its own and those inherited from registered base types — as overload groups keyed by the method's human-readable name. Each overload SHALL report its parameter types, return type, and constness, and a caller SHALL be able to distinguish overloads sharing a name by their parameter type lists.

#### Scenario: Enumeration includes inherited methods
- **WHEN** a derived class is registered and its registered base class declares reflected methods
- **THEN** enumerating the derived type's methods lists the base class methods as well as its own

#### Scenario: Overloads group under one name
- **WHEN** two registered methods share a human-readable name but differ in parameters
- **THEN** enumeration lists both under that name, distinguishable by their reported parameter types

### Requirement: Metadata is sufficient for by-name dynamic dispatch

Given a method's enumerated parameter types, a caller with no compile-time signature knowledge SHALL be able to invoke the method: materialize argument storage according to the reported parameter types, then invoke through the registry's existing call mechanism. The serialization-marker backdoor constructor SHALL remain outside of method enumeration.

#### Scenario: Dynamic invoke through reported types
- **WHEN** a test resolves a method by name, materializes argument values according to the reported parameter types, and invokes it on a live instance
- **THEN** the call executes with the same observable result as a compile-time-typed invocation of the same method
