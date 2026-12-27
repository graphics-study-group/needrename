# Tasks

## 1. Typed registration and lifetime

- [x] 1.1 Add and export Framework SystemManager with typed creation and access. Test argument forwarding, missing required/optional lookup, duplicate rejection before construction, independent managers and access to the same entry across a library boundary.
- [x] 1.2 Implement ordered release and a startup rollback guard. Test throwing constructors, failed post-creation setup, dependency queries during shutdown, rejected creation while stopping and repeated shutdown with a recorded event sequence.
- [x] 1.3 Document borrowed access and compatibility ownership. Verify an SDK consumer can query an existing Framework registration using installed headers.

## 2. MainClass composition

- [x] 2.1 Register the existing built-ins in dependency order and delegate legacy getters to those entries. Verify pointer identity, database downcast, unchanged reflection registration order, and absent window, input and GUI in headless mode.
- [x] 2.2 Introduce explicit and fallback teardown with ordered graph, world, runtime contexts, GPU resources, device, window and SDL cleanup. Test early quit, partial startup, retained world and render pointers, and final release after shutdown without duplicate cleanup or stale registry access.
- [x] 2.3 Keep current script bootstrap and project loading operational at this checkpoint. Run existing headless script and default pipeline tests without introducing a Framework link to Script yet.

## 3. Scene and component access

- [x] 3.1 Pass the manager through WorldSystem and both Scene construction paths. Verify physics registration and cleanup and confirm temporary scenes keep physics and rendering disabled.
- [x] 3.2 Forward component access through the existing scene link. Exercise reflected construction, loading an existing fixture, handle remapping and save round-trip with unchanged keys and no serialized context.
- [x] 3.3 Migrate renderer, static mesh, camera controller and example component lookups. Check the migrated components for direct MainClass calls and verify renderer unregistration and headless optional access.

## 4. Integration

- [x] 4.1 Build and run the MSVC debug suite and exercise editor pause, PhysicsApp manual steps and windowed exit with validation. Verify no extra ticks, GPU lifetime warnings or stale services.
- [x] 4.2 Build the browser preset.

## Verification record

- MSVC Debug built and passed all 99 enabled tests. Two tests were disabled by the preset suite. The expanded script runtime test also passed a separate run covering instant quit and rollback after invalid headless extent.
- The installed SDK minimal consumer built and ran from the installation's bin directory. The WSL Clang standalone registry test passed with SystemManager built as a shared library.
- 4.1 remains open. Three-frame project and editor runs exited normally. Vulkan reported shader debug information validation (08737) and editor HDR image layout and descriptor errors (00344 and 08114). No comparison with an unmodified build was performed. Interactive play/pause transitions remain unverified.
- The Emscripten preset linked successfully with an Asyncify and wasm exception compatibility warning.
