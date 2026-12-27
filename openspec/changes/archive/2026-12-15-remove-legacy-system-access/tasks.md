# Tasks

## 1. Retire compatibility

- [x] 1.1 Migrate callers and remove dedicated getters, including shutdown tests.
- [x] 1.2 Implement exclusive registration and borrowed window access. Test concrete deletion and document lifetime.
- [x] 1.3 Validate active changes, MSVC Debug suite, installed SDK and browser build.

## Verification

- MSVC Debug passed all 99 enabled tests. The suite disabled gpu_sum_by_key_bench and xpbd_contact_friction_test. The installed SDK minimal consumer built and exited successfully.
- Emscripten linked successfully with the existing Asyncify and Wasm exception warning. Browser execution was not tested.
- Project loading and editor smoke runs exited successfully after three frames each. The earlier compatibility build and this build reported the same Vulkan validation IDs (08737 for project loading, 00344 and 08114 for the editor). Interactive editor pause remains unverified.
- All five active changes passed strict validation. Archive introduce-framework-system-manager before this change to apply the removal delta in order.
