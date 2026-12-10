## Why

The engine needs a script runtime: scripts as first-class project assets drive GameObject behaviour with Unity-MonoBehaviour-style lifecycle, and the hardcoded render-graph builders are already documented placeholders slated to move into "the scripting system once it exists" (`openspec/specs/framework-module`, ComplexRenderGraphBuilder). This change lands the runtime itself — the Luau VM, the reflection-driven binding with zero per-class handwritten glue, and script components as assets — built on the method metadata from `add-reflection-method-metadata`.

## What Changes

- Vendor Luau as a `third_party/` submodule wired in the house pattern, neutralizing upstream's self-applied legacy Emscripten exception flags (which conflict with the build's ambient native wasm exception handling), and build `luau-analyze` as a native host tool from the same pinned source.
- New engine module `EngineScript` (`engine/Script/`, `meta_script`): a `ScriptRuntime` VM host (create/compile/instantiate/invoke, boot after reflection registration, shutdown after scene teardown), a generic reflection proxy exposing every registered type through cached metatables, and error containment that never lets script errors escape the frame loop.
- `ScriptComponent` (new reflected component) driven entirely by the existing component machinery: `Awake` acquires and instantiates, deferred `Init` maps to Lua `OnStart`, `Tick` maps to `OnUpdate` (one boundary call per component per frame), destruction maps to `OnStop`. No MainClass loop or hook changes.
- `ScriptAsset` (new reflected asset, ShaderAsset-style `.luau` source sidecar, source-only v1), a `ScriptPropertyBag` for declared per-instance values, an importer branch for `.luau`, `engine://` preloaded base module (`ScriptBehaviour`), and `res://` require resolution over the asset database.
- Inspector: a registered component inspector renders declared script properties by type and pushes edits to live instances.
- A headless benchmark test measuring per-frame script drive cost and reflection-proxy crossings, backing the documented driver-upgrade trigger.

## Capabilities

### New Capabilities

- `script-runtime`: the VM host and its ordering constraints, the reflection proxy over all registered types, component lifecycle mapping, per-instance error containment, require resolution, and class-name invocation from C++.
- `script-assets`: `ScriptAsset` source-only form, `ScriptComponent` fields and property bag with its v1 type set, importer branch, inspector integration with live push, and the v1 deferrals (no asset-picker UI, no hot reload).

### Modified Capabilities

- `module-target-naming`: `EngineScript` joins the shared-library target family, the `Engine` aggregate, the DLL product-name rule, and the `meta_script` reflection-target family.
- `asset-type-placement`: script-domain asset types live under `engine/Script/` (asset core remains dependency-free and untouched).

## Impact

- Code: `third_party/CMakeLists.txt` (+luau vendoring, +luau-analyze host target), `engine/Script/` (new module), `engine/CMakeLists.txt` (module order, `Engine` aggregate), `engine/Framework/Import/Importer.cpp` (`.luau` branch), editor inspector registrations, `cmake/install_rules.cmake` (module export, luau-defs install).
- Boot/shutdown: application hosts call `ScriptRuntime::Initialize` after `MainClass::Initialize` (post reflection registration, pre scene load) and `ScriptRuntime::Shutdown` after world teardown; `Framework` never links `Script` (all flow rides Component virtuals). Manual-loop hosts need no new calls (they already drive the tick queue).
- Serialization: `%type` names `Engine::ScriptAsset` / `Engine::ScriptComponent` are final from day one; scene save/load rides the standard machinery unchanged.
- Dependencies: requires `add-reflection-method-metadata` (proxy method dispatch, declarations). Browser build: uniform C++ exception handling (ambient wasm-EH) — no longjmp mode.
