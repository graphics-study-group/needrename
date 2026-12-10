## 1. Vendoring and tooling

- [ ] 1.1 Add the Luau submodule and `third_party/CMakeLists.txt` wiring with forced cache options (no tests/CLI/web), and verify `Luau.Compiler`/`Luau.VM` build under the msvc and linux presets — **msvc verified; the linux preset has not been run in this environment**
- [x] 1.2 Neutralize upstream's Emscripten exception-flag block (patched pin branch or wrapper), and verify the emscripten configure compiles Luau targets under the ambient native wasm exception mode (inspect generated compile/link flags)
- [x] 1.3 Add the `luau-analyze` host tool target (native only, host-tools family), and verify the binary type-checks a sample script against a declarations file

## 2. Module skeleton

- [x] 2.1 Create `engine/Script/` with the module CMake shape, `meta_script` generation, `EngineScript` DLL wiring into module order and the `Engine` aggregate, and verify the build plus `module-target-naming`/`asset-type-placement` delta scenarios (target/DLL/meta names) hold
- [x] 2.2 Implement `ScriptRuntime` VM host (create, safe stdlib subset, facade table registration, error reporting sink) with the documented boot/shutdown ordering, and verify a headless test creates the VM after engine initialization and tears it down after scene destruction

## 3. Reflection proxy

- [x] 3.1 Implement the generic proxy (per-Type metatable, member-pointer upvalues, scalar/string/bool/vector marshalling, handle re-resolution) and verify a headless script reads and writes a reflected component member and observes engine-side effects
- [x] 3.2 Implement method dispatch (name + argument count, per-parameter coercion using method metadata) and verify a headless script invokes a reflected method and receives its result
- [x] 3.3 Verify stale-handle safety: a headless test destroys the underlying object mid-frame and confirms subsequent proxy accesses yield the dead-object result without crashing

## 4. Components and assets

- [x] 4.1 Implement `ScriptAsset` (source-only sidecar, load-time compile) and the `.luau` importer branch, and verify an import → database registration → reload round-trip compiles the source
- [x] 4.2 Implement `ScriptComponent` + `ScriptPropertyBag` (v1 type set, enum-as-string, eager acquisition at Awake), and verify a scene save/load round-trip restores reference and values through the standard machinery
- [x] 4.3 Wire the lifecycle mapping (`Awake`→instantiate, deferred `Init`→`OnStart`, `Tick`→`OnUpdate`, destructor→`OnStop`), and verify a headless scene run observes start-once, per-frame updates in component order, and stop at teardown (VM alive)
- [x] 4.4 Implement the `engine://ScriptBehaviour` preloaded base class with `Properties` metadata merge (defaults ← bag), and verify declared defaults apply and stored values override them
- [x] 4.5 Implement `require` resolution (`engine://` preloads, `res://` via the asset database, per-VM GUID cache), and verify two scripts requiring the same path share one module and the engine base module resolves without the asset database
- [x] 4.6 Register the script component inspector (declared-property rendering by type, bag writes, live push when an instance is running), and verify an editor build renders properties and a live edit reaches the running instance
- [x] 4.7 Implement class-name invocation (`ScriptRuntime::Invoke` scanning scene components), and verify a C++-side invocation reaches all live instances of a script class

## 5. Hardening

- [x] 5.1 Implement per-instance error containment, and verify a throwing `OnUpdate` is reported with script name/location, disables only that instance, and leaves the loop and other instances running
- [ ] 5.2 Add the browser pcall smoke (script raises and catches through the VM boundary), and verify the browser page continues running — **the smoke runs on the host (`script_pcall_test`) and the browser preset builds; running the page itself needs a browser with WebGPU**
- [x] 5.3 Add the headless benchmark (two or more dummy-component counts plus a reflection-proxy member-access micro-benchmark), and verify it runs headless and records the measured numbers in this change's documentation
- [x] 5.4 Add SDK/install bits: export `EngineScript` through the install rules, install hand-written Luau definitions (base class, runtime facade) to the shipped definitions location, and verify an external `find_package(needrename)` consumer can link the engine and its script types register
- [x] 5.5 Full-suite verification: build all presets, run `ctest`, and confirm existing serialized fixtures load unchanged (additive `%type`s only)
