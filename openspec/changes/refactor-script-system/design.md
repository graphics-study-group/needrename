## Context

A single ScriptRuntime currently handles component, editor and pipeline operations through raw Luau calls. Native builds use DLLs and browser builds static libraries.

## Goals / Non-Goals

Isolate ownership and make public contracts explicit. Exclude hot reload, parallel groups, generic external SDK support and ArrayField redesign.

## Decisions

1. Move asset ownership upward. Keep module identity separate from source-content compilation keys and VM-local exports. Do not share mutable state between environments.
2. Stop before erasing handles. Distinguish a play session ending from physical destruction. Use Ready, Running, Failed and Stopped transitions. Keep Init and Tick serial.
3. Separate configuration, instance state and public proxies. Native values copy, references resolve by handle and transient contexts expire after calls.
4. Keep generic reflection independent of Luau. Compile generated fragments in the host and assemble declarations per environment.

## Risks / Trade-offs

Separate states cost memory but preserve pipeline callbacks across game resets. Guard against stale handles, schema drift, stale generated files and accidental API exposure with negative tests.

## Migration Plan

Land P0 before behaviour changes, then P1 and P2. Migrate bundled assets in place retaining metadata IDs. Roll back source and fixtures together if regression checks fail.

## Implementation decisions

- The manager holds one game environment per play session, a long-lived pipeline environment and a lazy inspection environment. Each environment owns one ScriptVM. A host-local bytecode cache uses the full source with fixed compiler settings. A coroutine may load on its own stack while its registry references belong to the stable VM root.
- Component handles are tracked across scenes. BeginPlay prepares them, while the scene still owns Init dispatch. EndPlay resolves a snapshot before retiring gameplay. WorldSystem clears an unused scene before erasing the resolver entry.
- Runtime ScriptValue is a variant of copied values and VM-bound references. Persistent ScriptPropertyValue and ScriptPropertyBag stay with ScriptComponent. Inspector reset removes the stored override outside play and restores the authored value during play.
- EngineScript is internal. Direct BindObject remains available for explicit low-level test objects. Framework always installs its opt-in registry. Per-module reflection fragments and declarations use one CMake module list. The hand-authored service facade uses ScriptCallContext and type declarations, with component tokens derived from the latter.
- Full game and pipeline scripts are checked against distinct declaration sets in one manifest. No scheduler, locks, execution groups, ArrayField migration or legacy source names were added.
