# Proposal

## Why

System lifetimes are split between MainClass members, global lookups and host code. Framework needs one place to construct dependencies and release them safely while components can still unregister during world teardown.

## What Changes

- Add a typed SystemManager owned by MainClass in EngineFramework. Explicit registration controls startup, rollback and reverse shutdown across library boundaries.
- Route component lookups through their existing scene. Keep the MainClass singleton and shared-pointer getters during migration.
- **BREAKING** Direct WorldSystem construction requires its owning manager. Component constructors, saved scenes and the manual frame loops keep their existing contracts.
- Verify this change with the current script bootstrap still in place. The separate script change will register ScriptSystem and migrate VM ownership.

## Capabilities

### New Capabilities

- `system-management` covers typed registration, lifetime, failure and compatibility guarantees.
- `component-system-access` covers scene-scoped lookup, optional services and component construction.

### Modified Capabilities

- `framework-module` assigns system composition and phased shutdown to Framework while retaining its public entry point.

## Impact

Affects MainClass, WorldSystem, Scene, Component, renderer components, app and example components, and tests. Lower modules retain explicit dependencies. Dynamic plugin loading, replacement of the global handle resolver, process-wide runtime registries and concurrent engine instances stay outside this change.
