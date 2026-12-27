
## 1. P0 Ownership and assets

- [x] 1.1 Implement and test source identity.
- [x] 1.2 Implement and test component teardown.
- [x] 1.3 Implement and test runtime isolation.
- [x] 1.4 Implement and test graph ownership.

## 2. P1 Behaviours and editor

- [x] 2.1 Implement and test game sessions.
- [x] 2.2 Implement and test public access.
- [x] 2.3 Implement and test property editing.

## 3. P2 Reflection and tooling

- [x] 3.1 Implement and test native api.
- [x] 3.2 Implement and test host generation.
- [x] 3.3 Implement and test typed authoring.

## 4. Integration

- [x] 4.1 Document architecture and verify native builds, regression tests, strict analysis and OpenSpec.

## Acceptance evidence

- P0: script_system_test checks cache identity, failed loads and VM affinity. script_asset_test covers reimport, coroutine imports and session teardown across scenes. script_pipeline_test retains stale graph and command proxies to check rejection.
- P1: script_runtime_test exercises failed startup, failed update, live proxy writes and shutdown. script_asset_test checks saved overrides, reset, duplicate matches and calls before startup.
- P2: script_runtime_test exercises generated properties, native methods and typed component tokens. luau_analyze_game_scripts and luau_analyze_pipeline_scripts check shipped sources. luau_analyze_invalid_api requires four specific type errors.
- Integration: see [the ScriptSystem wiki](../../../wiki/script_system.md) for the MSVC commands, runtime contract and deferred work.
