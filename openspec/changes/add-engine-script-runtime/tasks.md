The completed items below retain prior evidence. Reopened items require verification against the independent ScriptSystem. For the dependency reversal, coordinate sections 2-4 with the Framework facade and host changes in the two pipeline plans.

## 1. Vendoring and tooling

- [ ] 1.1 Add the Luau submodule and `third_party/CMakeLists.txt` wiring with forced cache options (no tests/CLI/web), and verify `Luau.Compiler`/`Luau.VM` build under the msvc and linux presets — **msvc verified; the linux preset has not been run in this environment**
- [x] 1.2 Neutralize upstream's Emscripten exception-flag block (patched pin branch or wrapper), and verify the emscripten configure compiles Luau targets under the ambient native wasm exception mode (inspect generated compile/link flags)
- [x] 1.3 Add the `luau-analyze` host tool target (native only, host-tools family), and verify the binary type-checks a sample script against a declarations file

## 2. Module skeleton

- [ ] 2.1 Reverse CMake and metadata dependencies in the coordinated migration. Verify a clean EngineScript build without Framework, Render, Rhi, Physics or ImGui, then a complete build with meta_script before meta_framework and exactly one registration per type.
- [ ] 2.2 Extract instance-owned ScriptSystem, modules, calls, errors and results. Test a source-only sum, independent instances, syntax and call failures, and subsequent successful calls with no scene, assets, window or GPU.
- [ ] 2.3 Replace global VM, proxy caches and require lookups with per-VM state. Test two systems with distinct modules of the same name, destroying one while the other remains callable. Verify the sandbox rejects changes to host globals.
- [ ] 2.4 Register ScriptSystem through MainClass after the application type callback. Verify editor custom types on first load, rollback after failed binding and automatic OnStop for all scenes before VM closure.

## 3. Reflection proxy

- [ ] 3.1 Split generic proxy dispatch from Framework object resolution (per-Type metatable, member-pointer upvalues, scalar/string/bool/vector marshalling, handle re-resolution) and verify a headless script reads and writes a reflected component member and observes engine-side effects
- [x] 3.2 Implement method dispatch (name + argument count, per-parameter coercion using method metadata) and verify a headless script invokes a reflected method and receives its result
- [x] 3.3 Verify stale-handle safety: a headless test destroys the underlying object mid-frame and confirms subsequent proxy accesses yield the dead-object result without crashing

- [ ] 3.4 Register a non-scene reflected value and native function from a standalone tool. Test overloads, const rejection, copied return lifetime and independence from behavior inheritance.

## 4. Components and assets

- [ ] 4.1 Separate `ScriptAsset` source from Framework property decoding and implement VM-scoped loading (source-only sidecar, load-time compile) and the `.luau` importer branch, and verify an import → database registration → reload round-trip compiles the source
- [ ] 4.2 Move `ScriptComponent` into Framework with scene-scoped system lookup + `ScriptPropertyBag` (v1 type set, enum-as-string, eager acquisition at Awake), and verify a scene save/load round-trip restores reference and values through the standard machinery
- [x] 4.3 Wire the lifecycle mapping (`Awake`→instantiate, deferred `Init`→`OnStart`, `Tick`→`OnUpdate`, destructor→`OnStop`), and verify a headless scene run observes start-once, per-frame updates in component order, and stop at teardown (VM alive)
- [ ] 4.4 Register the component-only `engine://ScriptBehaviour` preloaded base class with `Properties` metadata merge (defaults ← bag), and verify declared defaults apply and stored values override them
- [x] 4.5 Implement `require` resolution (`engine://` preloads, `res://` via the asset database, per-VM GUID cache), and verify two scripts requiring the same path share one module and the engine base module resolves without the asset database
- [ ] 4.6 Register the script component inspector (declared-property rendering by type, bag writes, live push when an instance is running), and verify an editor build renders properties and a live edit reaches the running instance
- [ ] 4.7 Move class-name invocation to Framework (scan scene components), and verify a C++-side invocation reaches all live instances of a script class

- [ ] 4.8 Test deferred source reads before binding, project GUID caching, relative require, inspector access and stale handles after migration. Verify no global ScriptRuntime lookups in components, importer or asset loading.

## 5. Hardening

- [x] 5.1 Implement per-instance error containment, and verify a throwing `OnUpdate` is reported with script name/location, disables only that instance, and leaves the loop and other instances running
- [ ] 5.2 Add the browser pcall smoke (script raises and catches through the VM boundary), and verify the browser page continues running — **the smoke runs on the host (`script_pcall_test`) and the browser preset builds; running the page itself needs a browser with WebGPU**
- [ ] 5.3 Add the headless benchmark (two or more dummy-component counts plus a reflection-proxy member-access micro-benchmark), and verify it runs headless and records the measured numbers in this change's documentation
- [ ] 5.4 Add SDK/install bits: export `EngineScript` through the install rules, install hand-written Luau definitions (base class, runtime facade) to the shipped definitions location, and verify separate installed consumers for standalone execution and Framework component registration, including updated headers and SDK documentation
- [ ] 5.5 Full-suite verification: build all presets, run `ctest`, and confirm existing serialized fixtures load unchanged (additive `%type`s only)
