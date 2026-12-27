## Context

The initial implementation placed the component, importer, object proxies and graph facade in EngineScript. This made its CMake and reflection targets depend on Framework. Hosts then had to register a static pipeline factory and coordinate a global VM. This revision supersedes that bootstrap decision. See proposal.md for the scope and the archived reflection capabilities for method metadata and declaration generation.

## Goals / Non-Goals

A standalone consumer can run a module with no scene, GPU or project. Framework adds behavior and rendering to its managed VM. Existing assets, script APIs, ticking, error isolation and manual loops remain compatible. Batch dispatch, hot reload, baking and editor pipeline migration stay deferred.

## Decisions

**D1: Component self-driven dispatch through the existing tick queue.**
`ScriptComponent` overrides the standard virtuals: `Awake` acquires the asset, compiles, instantiates the Lua instance; deferred `Init` maps to Lua `OnStart` (engine semantics already match Unity `Start`: all siblings ready); `Tick` performs one boundary call to the instance's `OnUpdate`; destructor maps to `OnStop`. Alternative (batch driver + registry) was the original project constraint; it was consciously retired: the per-frame delta is one boundary call per component (~sub-microsecond), error attribution is free at each call, and no registry bookkeeping (add/remove timing) exists to get wrong. Precedent: app-side `CameraControllerComponent::Tick`.

**D2: Documented upgrade trigger, reversible without script changes.**
If measured `component_count × per-call cost` exceeds ~3% of frame budget (benchmark below), the driver may be swapped for a batch dispatcher internally; script-visible signatures are unchanged by construction. The correct first response at ~10k hot entities is not an engine batch but a single manager script iterating Lua-side arrays (Luau's fast tables/native vectors), which needs no engine change.

**D3. Independent ScriptSystem and explicit host binding**

EngineScript owns VM creation, safe libraries, compilation, module and instance references, protected calls, results and release. Expose source loading and a host binding interface for functions, value conversion, preloads and resolution. Pass a per-VM context to native callbacks, including `require`, and keep metatable binding storage and counters with that VM. Remove `g_runtime`, static lifecycle accessors, global field/method vectors and current-VM probes. Retire references before closing their VM. Keep Luau implementation dependencies private and provide the operations the Framework facade needs through the binding interface.

Framework registers ScriptSystem through SystemManager after engine reflection and an optional application registration callback (move the editor example's `RegisterAllTypes` here). Install the host bindings, importer, module resolver and behavior preload before sandbox finalization and project loading. Make the frozen VM ready before creating the world. Resolve world-dependent operations on demand through a borrowed Framework context. Reject premature calls without constructing a world recursively. The standalone path can finalize with no host additions.

On shutdown, stop dispatch, drain GPU work, release graphs, tear down all scenes while their manager, VM and resolvers are live, then retire host bindings and close the VM. A failed startup unwinds the same completed stages. No host owns a second VM. The installed SDK example that registers types without a world uses explicit registration and a standalone VM.

**D4. Generic proxy with host-provided identity resolution**

EngineScript owns AnnoRefl dispatch and generic values. Framework owns `ScriptObjectRef` roots that carry object/component handles and resolve them on every access. The VM knows how to call the resolver and represent a dead target. Keep the resolver alive until the last proxy is gone. Nested values keep a root plus field path or a copied result.


Per-Type metatable materialized on first touch; each field/method closure binds its member pointer as a lightuserdata upvalue (no per-access registry lookup, per the metadata change). Every object access re-resolves the stored handle value (dead object → inert result); writes through const-typed members reject; by-value method returns are copied out immediately (`Var` is move-only and owns heap returns). `glm::vec3` maps to Luau's native vector (no allocation). All registered types are exposed (red-line engine types are unreflected by construction); curation is rejected as a maintenance tax.

**D5: Overload policy: name + argument count, coerce per stored parameter types.**
Matches the metadata change's guarantees; the reflected surface currently has effectively unique method names, so full overload scoring is out of scope.

**D6: `ScriptAsset` is ShaderAsset-shaped, source-only.**
`.luau` source in a numbered `%extra_data` sidecar; load compiles through the VM (Luau's compiler embeds everywhere, unlike the GLSL toolchain — no baking needed). No store-mode field in v1; bytecode mode, if ever needed for source hiding, is additive JSON and ships with a baker then. `%type` strings frozen from day one.

**D7. Framework owns component data**

Keep `ScriptAsset` source, name, class and GUID in EngineScript. Split scalar `ScriptValue` from Framework's handle-bearing `ScriptPropertyValue`. Decode declarations into Framework-owned data per VM and asset identity. Supply a scoped asset-load callback through the script host interface for eager compilation. Detach it on rollback and shutdown. A source read without a VM defers evaluation until Framework first loads, inspects or activates it. Inspector, importer and instances use the same declarations. Never retain a VM reference on a serialized asset.


Like `AssetRef`'s custom GUID-only serialization, the bag serializes as JSON under the standard component-field key automatically; it is pure data (survives the documented double deserialization of scene assets). Declared `Properties` metadata (name/type/default) drives default-merge at instantiate, inspector rendering, and per-type marshalling; v1 type set: number/string/bool/vector/AssetRef/ComponentHandle/ObjectHandle/enum-as-string.

**D8: `require` resolves `engine://` from VM preloads, `res://` through the asset database.**
The VM caches by resolved identity. Framework provides GUID resolution for project paths, relative paths and preloaded `engine://ScriptBehaviour` without requiring a mounted project. Only component instantiation applies behavior inheritance, merges defaults and assigns `self.gameObject` and `self.component`. Generic module loads and pipeline scripts do not inherit it. Framework invokes `OnStop` before releasing an instance.

**D9: Vendoring in the house pattern, with Emscripten flag neutralization.**
`third_party/luau` submodule + `add_subdirectory(... EXCLUDE_FROM_ALL SYSTEM)` with forced cache options; warning silencing and PIC come free from existing machinery. Upstream's CMake adds legacy `-fexceptions` to its own targets under Emscripten, which would override the ambient `-fwasm-exceptions` (target-level options order after directory-level) and split exception modes across the link: the vendored pin must carry a minimal patch (or wrapper) neutralizing that block, with a browser pcall smoke test as the guard (the `fastgltf` `no-download` branch is the precedent for pinning a patched branch). `luau-analyze` builds as a native host tool from the same pin (analyzer/VM version lockstep). Luau targets compile under the tree's C++20; pin `CXX_STANDARD 17` only if upstream conformance demands it.

**D10: Class-name invocation scans, it does not index.**
The Framework class-invocation helper scans the scene's script components (the `WorldSystem::UpdateLightData` scan pattern) and calls each live instance — no registry to maintain. Invocation is a low-frequency path; scripts needing name-based registries build them in Lua.

## Risks / Trade-offs

- [Proxy crossings dominate script cost] -> upvalue caching kills per-access lookups; discipline guidance (hot state in Lua fields) plus the benchmark keep the surface honest.
- [`Var` ownership footguns] -> copy-out-immediately rule in the bridge; no Lua-owned `Var` handles.
- [VM must outlive scene teardown] -> shutdown ordering is a documented, testable constraint (`OnStop` test covers it).
- [Upstream Luau flag churn on Emscripten] -> pinned patched branch + pcall smoke test fail loudly on toolchain changes.
- [Single VM cross-scene state] -> deliberate (system data sharing); object safety comes from handle re-resolution, not isolation.

## Migration Plan

1. Land `introduce-framework-system-manager` with the original bootstrap still supported. Extract the instance execution API, binding interface and standalone tests first.
2. In one buildable migration, move the component, scene bridge, property data, importer and behavior module to Framework. Move pipeline bindings with `add-render-graph-scripting` and replace the factory and callers with `builtin-default-pipeline`. Remove reverse edges before enabling the private Framework link. A forward declaration cannot fix a link or metadata cycle.
3. Generate `meta_script` from lower modules only, then `meta_framework` with script metadata available. Register Script after Render and before Framework. Update export macros, includes, SDK type lists, Luau definitions and analyzer inputs. Verify a clean build and an installed consumer. Revert the coordinated moves together if a platform fails. Serialized data needs no rollback.

## Measurements (before the revision)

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

## Verification notes (before the revision)

- The browser build compiles the VM and the bindings with the ambient wasm-EH:
  the emscripten preset builds every target, and the generated build files carry
  `-fwasm-exceptions` with no `-fexceptions` anywhere in the tree.
- The pcall smoke that the browser spec scenario describes is exercised on the
  host (`test/engine/headless/script_pcall_test`) through the same VM call
  boundary; running the page itself needs a browser with WebGPU and is left as a
  manual step.

## Migrated verification (cf421389)

- Clean MSVC Debug build of just script_system_test in build/script-only-final passed and ran without Framework, Render, Rhi, Physics or ImGui. Core stages its SDL runtime dependency. The installed Debug SDK script, reflection and minimal consumers all exited successfully.
- ScriptSystem owns each VM and the generic reflection bridge. Framework owns the managed ScriptRuntime bindings, property decoding, component lifecycle and graph facade. The host registers application types before creating the scripting systems. The Windows VM exports a single implementation shared with Framework.
- The ImGui inspector harness rendered Probe with speed 1, mode Slow and label probe. Updating speed to 10 through SetProperty reached the running instance on the next tick. This exercised the property setter programmatically.
- The standalone Emscripten script_pcall_smoke.html page caught a Luau error, recovered from a failed host call and displayed “Luau recovered and returned 42” on the next animation frame. The full WebGPU editor page crashed during loading in the embedded browser. Its runtime remains unverified.
- Release script_benchmark_test, 60 frames, measured 1.362 / 7.817 / 16.630 / 37.278 ms total for 100 / 500 / 1000 / 2000 components respectively (0.227 / 0.261 / 0.277 / 0.311 microseconds per call). 100001 proxy reads took 42.574 ms (0.426 microseconds each). At 2000 components the measured 0.621 ms per frame exceeds the earlier 3% threshold for a 16.6 ms budget.
