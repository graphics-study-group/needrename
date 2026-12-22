## Why

Pipeline authors need to describe a complete frame through the existing graph compiler. The binding needs renderer and world access, so Framework owns the integration and EngineScript stays usable by standalone tools.

## What Changes

- Move the builder facade, command table, pass callbacks and pipeline script invocation to Framework. Supply the managed ScriptSystem, renderer, camera access and optional overlay explicitly.
- Preserve atomic installation, per-pass error isolation, level overrides, the high-level Luau interface and analyzer coverage. An absent override leaves pipeline choice to the host.
- Verify the port against the original C++ pass structure and a recorded windowed comparison. The builtin default change owns the shipped asset and removal of the fallback.

## Capabilities

### New Capabilities

- `render-graph-scripting` defines graph authoring, callback ownership, selection, error containment and port acceptance.

### Modified Capabilities

None.

## Impact

**BREAKING** C++ facade headers move from `engine/Script/Render` to Framework. Update test and SDK includes. The VM and Render libraries stay independent of each other. Coordinate the move with `add-engine-script-runtime` and `builtin-default-pipeline`. Present access remains engine-derived. The editor keeps its own C++ graph.
