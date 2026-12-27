# Proposal

## Why

End shared service ownership before integrating ScriptSystem so device teardown bounds system lifetimes.

## What Changes

- **BREAKING** Replace ten MainClass service getters with typed borrowed access.
- Give SystemManager exclusive ownership.

## Capabilities

### New Capabilities

### Modified Capabilities

- `system-management` replaces the transitional contract in introduce-framework-system-manager.

## Impact

Rebuild SDK consumers and migrate engine, apps, examples and tests. Keep singleton and scene data unchanged.
