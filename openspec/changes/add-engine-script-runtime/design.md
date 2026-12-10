## Context

The engine has: a component tick queue driving every component's `Tick()` via `Scene::AddTickEvent` → `ProcessEvents` (`Scene.cpp:228-232`, `MainClass.cpp:278/281`); synchronous `Awake` at FlushCmdQueue with deferred `Init` (`Scene.cpp:154-158`); destructor-based unregistration (no teardown virtual, `~RigidBodyComponent` precedent); explicit reflection registration at boot (`MainClass.cpp:167-173`); GUID-addressed assets with lazy `AssetRef` and eager-acquire-in-Awake precedent (`StaticMeshComponent`). See proposal.md for motivation. This change depends on `add-reflection-method-metadata` for method dispatch and declarations.

## Goals / Non-Goals

**Goals:**

- One instance kind only: script components, driven by existing engine machinery with zero new loop/hook surface in Framework.
- Zero per-class handwritten bindings: every registered type reachable through the reflection proxy.
- Scripts as assets with Unity-MonoBehaviour-parity lifecycle and serialized per-instance values.
- Measured (not assumed) drive cost, with a documented, reversible upgrade path.

**Non-Goals:**

- Batch/registry-driven script updates (deliberately retired in design; revisit trigger documented below).
- Engine-level "system script" instance kinds, hot reload, bytecode/baking, asset-picker UI, arrays/nested properties (all deferred, tracked in the handoff registry).
- Render-graph scripting (separate change).
- Binding anything outside the reflection registry or below the red lines (barriers, descriptor sets, frame lifecycle).

## Decisions

**D1: Component self-driven dispatch through the existing tick queue.**
`ScriptComponent` overrides the standard virtuals: `Awake` acquires the asset, compiles, instantiates the Lua instance; deferred `Init` maps to Lua `OnStart` (engine semantics already match Unity `Start`: all siblings ready); `Tick` performs one boundary call to the instance's `OnUpdate`; destructor maps to `OnStop`. Alternative (batch driver + registry) was the original project constraint; it was consciously retired: the per-frame delta is one boundary call per component (~sub-microsecond), error attribution is free at each call, and no registry bookkeeping (add/remove timing) exists to get wrong. Precedent: app-side `CameraControllerComponent::Tick`.

**D2: Documented upgrade trigger, reversible without script changes.**
If measured `component_count × per-call cost` exceeds ~3% of frame budget (benchmark below), the driver may be swapped for a batch dispatcher internally; script-visible signatures are unchanged by construction. The correct first response at ~10k hot entities is not an engine batch but a single manager script iterating Lua-side arrays (Luau's fast tables/native vectors), which needs no engine change.

**D3: `ScriptRuntime` is the irreducible VM host.**
Owns the single `lua_State`, safe stdlib subset, facade tables, preloaded `engine://` modules, require cache, and error reporting. Created after reflection registration, destroyed after world teardown (so `OnStop` in component destructors sees a live VM). `Framework` never links it: the app calls `Initialize`/`Shutdown` (same seam as asset/render runtime seeding; tests may seed their own).

**D4: Generic proxy over the whole registry.**
Per-Type metatable materialized on first touch; each field/method closure binds its member pointer as a lightuserdata upvalue (no per-access registry lookup, per the metadata change). Every object access re-resolves the stored handle value (dead object → inert result); writes through const-typed members reject; by-value method returns are copied out immediately (`Var` is move-only and owns heap returns). `glm::vec3` maps to Luau's native vector (no allocation). All registered types are exposed (red-line engine types are unreflected by construction); curation is rejected as a maintenance tax.

**D5: Overload policy: name + argument count, coerce per stored parameter types.**
Matches the metadata change's guarantees; the reflected surface currently has effectively unique method names, so full overload scoring is out of scope.

**D6: `ScriptAsset` is ShaderAsset-shaped, source-only.**
`.luau` source in a numbered `%extra_data` sidecar; load compiles through the VM (Luau's compiler embeds everywhere, unlike the GLSL toolchain — no baking needed). No store-mode field in v1; bytecode mode, if ever needed for source hiding, is additive JSON and ships with a baker then. `%type` strings frozen from day one.

**D7: `ScriptPropertyBag` is a reflected value type with custom archive methods.**
Like `AssetRef`'s custom GUID-only serialization, the bag serializes as JSON under the standard component-field key automatically; it is pure data (survives the documented double deserialization of scene assets). Declared `Properties` metadata (name/type/default) drives default-merge at instantiate, inspector rendering, and per-type marshalling; v1 type set: number/string/bool/vector/AssetRef/ComponentHandle/ObjectHandle/enum-as-string.

**D8: `require` resolves `engine://` from VM preloads, `res://` through the asset database.**
The base class module is versioned with the DLL, not an asset — avoids the bootstrap cycle (VM needs the base class before asset scanning is meaningful). Project modules resolve path → GUID via the database, cached per VM by GUID; cycle semantics are Luau-native.

**D9: Vendoring in the house pattern, with Emscripten flag neutralization.**
`third_party/luau` submodule + `add_subdirectory(... EXCLUDE_FROM_ALL SYSTEM)` with forced cache options; warning silencing and PIC come free from existing machinery. Upstream's CMake adds legacy `-fexceptions` to its own targets under Emscripten, which would override the ambient `-fwasm-exceptions` (target-level options order after directory-level) and split exception modes across the link: the vendored pin must carry a minimal patch (or wrapper) neutralizing that block, with a browser pcall smoke test as the guard (the `fastgltf` `no-download` branch is the precedent for pinning a patched branch). `luau-analyze` builds as a native host tool from the same pin (analyzer/VM version lockstep). Luau targets compile under the tree's C++20; pin `CXX_STANDARD 17` only if upstream conformance demands it.

**D10: Class-name invocation scans, it does not index.**
`ScriptRuntime::Invoke(className, method, args)` scans the scene's script components (the `WorldSystem::UpdateLightData` scan pattern) and calls each live instance — no registry to maintain. Invocation is a low-frequency path; scripts needing name-based registries build them in Lua.

## Risks / Trade-offs

- [Proxy crossings dominate script cost] -> upvalue caching kills per-access lookups; discipline guidance (hot state in Lua fields) plus the benchmark keep the surface honest.
- [`Var` ownership footguns] -> copy-out-immediately rule in the bridge; no Lua-owned `Var` handles.
- [VM must outlive scene teardown] -> shutdown ordering is a documented, testable constraint (`OnStop` test covers it).
- [Upstream Luau flag churn on Emscripten] -> pinned patched branch + pcall smoke test fail loudly on toolchain changes.
- [Single VM cross-scene state] -> deliberate (system data sharing); object safety comes from handle re-resolution, not isolation.

## Migration Plan

Vendoring + module skeleton land first (empty module, spec amendments verified by existing tests), then proxy, then assets/components, then inspector, then hardening. Each step keeps `ctest` green; scene/asset formats are purely additive (new `%type`s only).

## Open Questions

(none)

## Measurements

`test/engine/headless/script_benchmark_test` reports the two numbers this change's
design rests on. Both configurations were measured on the development machine
(RTX 3090, Windows 11) with the headless path only.

Drive cost, 60 frames per count, one empty `OnUpdate` per component:

| components | Debug total (ms) | Debug µs / component-frame | Release total (ms) | Release µs / component-frame |
| --- | --- | --- | --- | --- |
| 100 | 15.4 | 2.57 | 1.30 | 0.22 |
| 500 | 74.6 | 2.49 | 6.51 | 0.22 |
| 1000 | 152.4 | 2.54 | 14.13 | 0.24 |
| 2000 | 305.7 | 2.55 | 30.61 | 0.26 |

Reflection-proxy member read: 100 001 crossings in 307.0 ms Debug (3.07 µs per
crossing) and 29.4 ms Release (0.29 µs per crossing).

The upgrade trigger from D2 is `component_count × per-call cost > ~3% of frame
budget`. At the measured Release cost that is ~2000 components in a 16.6 ms
budget. Until a scene crosses that line the component-driven model stays: the
per-frame delta is one boundary call per component, error attribution is free, and
no registry exists to keep in step with component lifetimes.

## Verification notes

- The browser build compiles the VM and the bindings with the ambient wasm-EH:
  the emscripten preset builds every target, and the generated build files carry
  `-fwasm-exceptions` with no `-fexceptions` anywhere in the tree.
- The pcall smoke that the browser spec scenario describes is exercised on the
  host (`test/engine/headless/script_pcall_test`) through the same VM call
  boundary; running the page itself needs a browser with WebGPU and is left as a
  manual step.

