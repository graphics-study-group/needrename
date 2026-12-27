## Why

The runtime exposes VM internals and mixes asset ownership, scene callbacks and render graph lifetimes. Editor play cycles can retain gameplay state.

## What Changes

- **BREAKING** Separate VM execution from Framework sessions, script assets and component state.
- Define explicit script properties, public methods, native object lifetimes and environment-specific bindings.
- Generate declarations from the same descriptions and check shipped scripts offline.

## Capabilities

### New Capabilities

- `script-environments`: environment ownership, authoring and generated contracts.

### Modified Capabilities

- `script-component`: destruction and session transitions.
- `script-assets`: native source names, stable identities and edit versus play behavior.
- `script-runtime`: VM-local state and module identity.
- `script-binding`: explicit script visibility.
- `framework-module`: asset ownership and registration order.
- `module-target-naming`: remove the obsolete metadata target.

## Impact

EngineScript, Framework, Scene, editor, AnnoRefl, render pipelines, projects and CMake. No legacy asset compatibility or parallel execution.
