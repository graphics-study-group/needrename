# ScriptSystem architecture and Luau guide

**Scene decides when a component runs. ScriptSystem decides which environment is alive. ScriptVM owns the Luau objects in that environment.** These decisions have different lifetimes. A scene may disappear while gameplay continues, and gameplay can restart while an installed render graph keeps running.

Follow [FloatingMotion.luau](../projects/test_project/assets/scripts/FloatingMotion.luau) through this guide. Imagine two platforms in separate scenes. Both use the same script asset. Platform A overrides `amplitude` with 2 and platform B keeps the default of 1. Where do those two numbers live, and what happens when the editor stops play?

[Dependencies](#1-dependencies) · [Ownership](#2-ownership) · [Modules](#3-modules) · [Events](#4-events) · [Inspector](#5-inspector) · [Luau](#6-luau) · [Bindings](#7-bindings) · [Build](#8-build) · [Pipeline](#9-pipeline) · [Maintenance](#10-maintenance)

## 1. Dependencies

Arrows point from consumers to dependencies. This diagram shows the scripting boundaries, omitting unrelated libraries and transitive edges.

```mermaid
flowchart TD
    App["Game or editor"] --> FW["EngineFramework"]
    FW --> ES["EngineScript"]
    FW --> Assets["EngineAssetCore"]
    FW --> Render["EngineRender"]
    FW --> Physics["EnginePhysics"]
    FW --> Refl["AnnoRefl"]
    ES --> Refl
    ES --> Core["EngineCore"]
    ES -->|private| Lua["Luau.VM • Compiler • Common"]
```

**EngineScript** is the engine's internal runtime library. A test can create a [ScriptVM](../engine/Script/ScriptVM.h), bind a function, preload a module and invoke it without a world, a GPU or an asset database. This keeps the runtime testable without committing the project to an external SDK. Native builds use a shared library and Emscripten uses a static library. Luau headers and native stack operations stay inside this boundary.

**EngineFramework** supplies the meaning of a GUID, a scene handle, a lifecycle event and a render pass. [MainClass](../engine/Framework/MainClass.cpp) registers engine types, then application types, then creates the host's ScriptSystem through SystemManager. The editor and game share the component implementation. The editor additionally controls play transitions and presents the Inspector.

### Where a change belongs

Paths in the first column are relative to [engine](../engine). Start with the owner of the decision you want to change.

| Source | Responsibility | Delegates to |
| --- | --- | --- |
| [Script/ScriptVM.cpp](../engine/Script/ScriptVM.cpp) | Compile, seal globals, cache exports, detect cycles and run protected calls | Framework supplies asset identity and source |
| [Script/Value](../engine/Script/Value) | Represent runtime values and typed registry references | Component storage handles serialization |
| [Script/Binding](../engine/Script/Binding) and [Script/Private](../engine/Script/Private) | Define callback operations and accessors, implement native stack access | Framework chooses which APIs to install |
| [Framework/Script/ScriptSystem.cpp](../engine/Framework/Script/ScriptSystem.cpp) | Create environments and coordinate play across scenes | Scene schedules Init and Tick |
| [Framework/Script/ScriptEnvironment.cpp](../engine/Framework/Script/ScriptEnvironment.cpp) | Assemble one VM, cache schemas, prepare instances and invoke callbacks | ScriptComponent decides when to start and stop |
| [Framework/Script/Asset](../engine/Framework/Script/Asset) | Import source, preserve identity and resolve paths | The [asset database](asset_database.md) maps paths to GUIDs |
| [Framework/Script/Component](../engine/Framework/Script/Component) | Maintain the lifecycle flags, asset reference and saved overrides | The [game framework](game_framework.md) owns the scene objects |
| [Framework/Script/Binding](../engine/Framework/Script/Binding) and [ScriptBridge.cpp](../engine/Framework/Script/ScriptBridge.cpp) | Expose host services and convert scene handles | EngineScript dispatches proxy operations |
| [Framework/Script/Luau](../engine/Framework/Script/Luau) | Supply behavior helpers, type functions and handwritten declarations | CMake embeds sources and selects declarations |
| [Framework/Script/Render](../engine/Framework/Script/Render) | Scope builder and command access, retain pass callbacks | The renderer compiles and executes the graph |

## 2. Ownership

Solid arrows show ownership. Dotted arrows show a lookup, shared use or a reference that cannot keep its target VM alive.

```mermaid
flowchart TB
    SM[SystemManager] --> W[WorldSystem]
    SM --> SS[ScriptSystem]
    W --> Scene["Scene A / Scene B"]
    Scene --> C["ScriptComponent A / B"]
    SS --> G["Game environment"]
    SS --> I["Inspection environment"]
    SS --> P["Pipeline environment"]
    G --> V["Game VM"]
    I --> IV["Inspection VM"]
    P --> PV["Pipeline VM"]
    V --> M["One module export"]
    V --> S["Two instance tables"]
    C -. ScriptInstance .-> S
    SS -. ComponentHandle .-> C
    G -.-> BC[ScriptBytecodeCache]
    I -.-> BC
    P -.-> BC
    SS --> BC
```

Each of the three slots is lazy. [ScriptSystem](../engine/Framework/Script/ScriptSystem.cpp) holds the slots, a list of component handles and the shared compiler cache. Each [ScriptEnvironment](../engine/Framework/Script/ScriptEnvironment.cpp) builds its own registry, installs the host API and import handler, seals the VM globals, then manages calls and property schemas.

| Environment | Entry and lifetime | Available operations |
| --- | --- | --- |
| Game | `ActiveGame()` returns null in edit mode. `Game()` creates the environment on demand. `EndPlay()` destroys it. | Component instances, gameplay services, built-in behavior modules and asset imports |
| Inspection | `Inspection()` uses a separate VM while editing and returns Game during play. The separate VM can survive play transitions. | Evaluates module top levels for declarations. No lifecycle dispatch, time, keyboard or live component lookup |
| Pipeline | `Pipeline()` can outlive multiple game sessions. | Asset imports and scoped render objects. Gameplay modules and the gameplay `Engine` facade are absent |

**Why three environments?** A property preview should never start a game object. Stopping gameplay should never invalidate a render pass. Sharing bytecode saves compilation work while each VM keeps its own mutable tables, closures and module results.

### Data and lifetime

| Type | Holds | Valid until |
| --- | --- | --- |
| `ScriptAsset` and `AssetRef` | Source and a GUID-based resource reference | Asset management releases the resource. Scene data retains the GUID |
| `ScriptPropertyDeclaration` | Name, kind, default, description and optional numeric limits | The environment that cached the schema retires |
| `ScriptPropertyBag` | Named overrides made of serializable `ScriptPropertyValue` entries | The component is removed or an entry is reset |
| `ScriptModule` | One successful non-nil module result | Its VM retires |
| `ScriptInstance` | A reference to one component's `self` | The component releases its copy on stop. Other copies can retain the table only within the live VM |
| `ScriptValue` | Nil, number, boolean, string, vector or VM-bound table, function or userdata | Scalars copy by value. References require their original VM |
| `ScriptCallContext` | Borrowed stack operations and callback arguments | The current call frame ends |

[ScriptReference](../engine/Script/Value/ScriptReference.h) gives each reference a type tag, a stable root context, a shared registry slot and a weak lifetime token. Copies share the slot. The final release unrefs it if the owner still exists. `Push` rejects expired or foreign references. A coroutine can load a module on its own stack while the reference remains associated with the root VM. Native callbacks must retain a `ScriptFunction` when work continues after return. Capturing the temporary stack frame would leave a dangling pointer.

## 3. Modules

### Three different cache keys

```mermaid
flowchart LR
    A["./FloatingMotion"] --> R[ScriptModuleResolver]
    B["res://scripts/FloatingMotion"] --> R
    R --> D["AssetDatabase → GUID"]
    D --> L{"VM cache hit?"}
    L -->|yes| E["Cached export"]
    L -->|no| S["ScriptAsset source"]
    S --> C["Bytecode by source"]
    C --> X["Execute in caller VM"]
    X --> E
```

1. **Path → GUID.** [ScriptImporter](../engine/Framework/Script/Asset/ScriptImporter.cpp) writes sibling `FloatingMotion.asset` and `FloatingMotion.luau` files. Keep the metadata when editing or moving the source. Reimport at the registered path preserves identity. The archive's named source sidecar carries source only. Import validation compiles the chunk without running its top level.
2. **Source → bytecode.** The cache belongs to the host and uses the complete source string with fixed compiler settings. Two assets with identical text can share compilation work. Each asset still has its own identity.
3. **VM + module ID → export.** For an asset the key is its GUID string. A successful load caches the returned value, including `false`. Nil, a compile error, an uncaught module error or a circular load fails the request. Failed loads leave no partial export. Components and pipeline entry points require a table even though ordinary imports can return functions or scalars.

[ScriptModuleResolver](../engine/Framework/Script/Asset/ScriptModuleResolver.cpp) resolves `./` and `../` from the caller's chunk path. It normalizes paths within `res://` or `builtin://`, accepts a `.luau` suffix and rejects traversal above the mount. `engine://Script` and `engine://Types` use the environment's built-in module map. Reimporting a source does not evict a live VM export. A new game session resets Game only.

### Two platforms, one module

```mermaid
flowchart TB
    M["FloatingMotion module"] --> F["OnStart • OnUpdate • Public"]
    M --> D["Properties: amplitude = 1"]
    A["A: amplitude = 2"] --> IA["self A: amplitude 2, phase A"]
    B["B: no override"] --> IB["self B: amplitude 1, phase B"]
    IA -. lookup .-> M
    IB -. lookup .-> M
    M -. fallback .-> Base["ScriptBehaviour"]
```

The dotted path describes **lookup order**. The instance's `__index` closure checks the module first and the behavior library second. It never modifies the module's metatable. A field written to `self` is per instance. A mutable table defined at module scope is shared by both platforms, even across scenes. Allocate per-instance collections during `OnStart`.

## 4. Events

[Scene](../engine/Framework/World/Scene.cpp) owns objects and components. A script joins the same event queue as other components. The game starts with play enabled. The [editor host](../example/editor_run_game_example/main.cpp) ends that initial session before editing.

```mermaid
sequenceDiagram
    participant S as Scene
    participant C as ScriptComponent
    participant H as ScriptSystem
    participant E as Game environment
    participant V as ScriptVM
    S->>C: FlushCmdQueue / Awake
    C->>H: Register handle and query ActiveGame
    opt Game active
        C->>E: Instantiate with asset and overrides
        E->>V: Load or reuse module
        V-->>E: ScriptModule
        E-->>C: ScriptInstance
    end
    S->>S: Queue Init
    S->>C: ProcessEvents / Init
    C->>E: OnStart
    loop Active ticks
        S->>C: Tick
        C->>E: OnUpdate
    end
    S->>C: OnDestroy while owner resolves
    C->>E: OnStop if start attempted
    C->>H: Unregister handle
    S->>S: Remove handles and storage
```

The diagram follows a normal running component. Editing stops after registration until `BeginPlay()` prepares the registered handles across scenes. The host still queues Init for each scene it drives. `BeginPlay()` does not call `OnStart` directly. A second Init cannot start the same instance twice.

```mermaid
stateDiagram-v2
    [*] --> Attached
    Attached --> Ready: Instantiate succeeds
    Attached --> Failed: Preparation fails
    Ready --> Running: Init succeeds
    Ready --> Failed: OnStart fails
    Running --> Failed: OnUpdate fails
    Ready --> Stopped: No start attempted
    Failed --> Stopped: Cleanup
    Running --> Stopped: Cleanup
    Stopped --> Ready: Prepare next session
    Stopped --> [*]: Removed
```

These are conceptual states. [ScriptComponent](../engine/Framework/Script/Component/ScriptComponent.cpp) tracks the instance plus `m_started`, `m_running` and `m_failed`. A missing lifecycle function is optional. An escaping startup or update error disables that instance. Cleanup calls `OnStop` once if startup was attempted, including a failed startup. An instance removed before Init skips it.

**Two ways to stop.** `EndPlay()` resolves a snapshot of registered handles, stops their instances and releases Game. Components and scene overrides survive. Physical removal additionally unregisters the handle and releases the acquired asset. Scene removal calls `OnDestroy` while the owner still resolves. [WorldSystem](../engine/Framework/World/WorldSystem.cpp) clears unused scenes before erasing them from the registry.

## 5. Inspector

The [Inspector](../app/editor/Editor/engine_impl/Inspector/ScriptComponentInspector.cpp) reads the same declarations as instance creation. A declaration describes a field. The bag stores only overrides. A running instance contains the current value.

| Action | Platform A | Platform B |
| --- | --- | --- |
| Edit mode | Bag contains 2 | No entry, displays default 1 |
| Start | `self.amplitude = 2` | `self.amplitude = 1` |
| Edit A to 5 during play | Live value 5, stored value 2 | Still 1 |
| Reset A during play | Restores 2 | Still 1 |
| Stop and reset A in edit mode | Removes the override, displays 1 | Still 1 |

`Engine.Property` supports `Number`, `Boolean`, `String`, `Vector`, `Enum`, `GameObject`, `Component` and `Asset`. The editor shows identifiers for reference fields. Assign those through scene data. Declarations are sorted by name. A mismatched or out-of-range stored value falls back to the declared default. A bad default prevents instance creation. Numeric limits apply to validated configuration and Inspector edits. Direct Luau assignments follow ordinary language rules.

**Keep module initialization deterministic.** Inspection executes top-level code to obtain `Properties`. Put world access and input reads inside lifecycle functions. A module that reads `Engine.Time` during import can work in gameplay and fail in the Inspector.

## 6. Luau

This complete example separates authored speed, private displacement and a public reset operation. Strict checking is useful for shipped scripts. The runtime also accepts non-strict scripts.

```luau
--!strict
local Script = require("engine://Script")
local Motion = {}

Motion.Properties = {
    speed = Engine.Property.Number(2, {min = 0, max = 20, description = "Units per second"}),
}

type Self = Script.Behaviour<typeof(Motion.Properties)> & {
    origin: vector,
    distance: number,
}

function Motion.OnStart(self: Self)
    self.origin = self.gameObject.transform.position
    self.distance = 0
end

function Motion.OnUpdate(self: Self)
    if Engine.Input.IsKeyDown(Engine.Key.W) then
        self.distance += self.speed * Engine.Time.GetDeltaTime()
        self.gameObject.transform.position = self.origin + vector.create(0, 0, self.distance)
    end
end

Motion.Public = Script.Expose({
    distance = Script.ReadOnly(function(self: Self): number return self.distance end),
    Reset = function(self: Self)
        self.distance = 0
        self.gameObject.transform.position = self.origin
    end,
})

return Motion
```

[Script.luau](../engine/Framework/Script/Luau/Script.luau) infers instance fields from defaults and a public interface from `Script.Expose`. [ScriptBehaviour.luau](../engine/Framework/Script/Luau/ScriptBehaviour.luau) supplies lookup, logging and the public proxy at runtime. A type annotation alone never grants access.

### Calling another script

A second behavior on the same object can use this pattern once the target is running. Place the import at module scope and the remaining lines inside a callback.

```luau
local Motion = require("./Motion")

-- Inside a callback after startup
local peer = self:GetScript(Motion)
if peer and peer.distance > 10 then
    peer:Reset()
end
```

- `require` returns the shared module export. `GetScript` matches that export on the current GameObject. Zero matches return nil. Multiple matches raise an ambiguity error. `GetScripts` returns all matches.
- Finding a sibling during `OnStart` does not guarantee it has started. The proxy resolves its component handle and requires a running instance when a property is accessed or a method is called. A cached method performs the check again.
- `Script.ReadOnly` provides a getter. `Script.Property({get = ..., set = ...})` provides both directions. Keep private state on `self`. The proxy restricts access to the instance, while the module export itself is shared.
- C++ calls `environment.CallPublic(component, "Reset", {})` on a specific component. It returns call success. Native components use `self:GetComponent(Engine.CameraComponent)` or `GetComponents` with a VM-local token. A class name string cannot replace the token.
- `self:Log` delegates to `Engine.Log.Info`. Keyboard constants currently include `W`, `A`, `S`, `D` and `Space`. See the [game declarations](../engine/Framework/Script/Luau/Engine.d.luau) and [type aliases](../engine/Framework/Script/Luau/Types.luau).

## 7. Bindings

### What happens on a position write?

```mermaid
sequenceDiagram
    participant L as Luau
    participant P as ReflectionBridge
    participant H as ScriptBridge
    participant R as ScriptBindingRegistry
    participant T as Transform
    L->>P: self.gameObject.transform
    P->>H: Resolve ObjectHandle
    H-->>P: Live GameObject
    P->>R: Find transform getter
    R-->>L: Child proxy with parent resolver
    L->>P: transform.position
    P->>H: Resolve parent again
    P->>R: Read position
    R->>T: GetPosition()
    T-->>L: Copied vector
    L->>P: transform.position = value
    P->>R: Resolve target and check setter
    R->>T: SetPosition(value)
```

[ScriptBridge](../engine/Framework/Script/ScriptBridge.cpp) understands object and component handles. [ReflectionBridge](../engine/Script/ReflectionBridge.cpp) implements native proxy dispatch. [ScriptBindingRegistry](../engine/Script/Binding/ScriptBindingRegistry.h) associates the visible name with typed property accessors or an approved native method. The proxy resolves a nested Transform through its owner on every access. It never keeps a scene pointer alive.

The distinction matters when editing transforms. `gameObject.transform` is read-only because the owner supplies a getter. The returned object has a writable `position`. Reading `position` copies a vector. Assign the new vector back to invoke `SetPosition`. Deleting the owner invalidates future proxy access, while a copied vector remains usable.

### Adding a native API

1. Opt the type into `Script`. Use [GameObject](../engine/Framework/Object/GameObject.h) for a named field or [Transform](../engine/Core/Math/Transform.h) for an accessor pair. Preserve the existing native implementation.

```cpp
REFL_GETTER(position) const glm::vec3 &GetPosition() const;
REFL_SETTER(position) Transform &SetPosition(glm::vec3 position);
```

2. `REFL_PROPERTY(name)` exposes a field under a chosen name. `REFL_METHOD(GetParent)` selects a method. A getter alone yields a read-only property. `NoScript` excludes a member from script generation. The parser uses an explicit description or falls back to the brief Doxygen comment. Ordinary serialization annotations do not expose the entire type to gameplay.
3. Check the native type mapping and the runtime conversion together. Unsupported native names stop generation. The host translation unit must see complete C++ types. For a new service such as input, update [EngineAPI](../engine/Framework/Script/Binding/EngineAPI.cpp) and the game declarations together. The component token list is extracted from the declarations during configuration.
4. Test the allowed operation, a disallowed write and access after destruction. Check both runtime behavior and the strict analyzer. The standalone `ScriptVM::BindObject` test explicitly supplies a reflected type. Gameplay goes through the Framework registry.

## 8. Build

The arrows below follow **generated data**. A lower-level module can contribute a script API without linking Luau or Framework.

```mermaid
flowchart TD
    H["Annotated C++ headers"] --> A["AnnoRefl parser"]
    A --> R["Native registration"]
    A --> X["Project generator"]
    X --> B["meta_*.script.inc"]
    X --> D["meta_*.d.luau"]
    B --> C["ScriptContributions.inc"]
    C --> F["EngineFramework"]
    L["Script • ScriptBehaviour • Types"] --> E["EmbeddedModules.h"]
    E --> F
    R --> N["Reflection registry"]
    D --> M["Manifest / Game"]
    G["Engine and behavior declarations"] --> M
    P["RenderPipeline.d.luau"] --> Q["Manifest / Pipeline"]
    M --> T["luau-analyze"]
    Q --> T
```

| Stage | Owner | Output and consumer |
| --- | --- | --- |
| Configure | [EngineScript.cmake](../cmake/EngineScript.cmake) | Selects Core, Rhi, Asset, Physics, Render and Framework in order. Emits the include list and embeds the three checked sources |
| Parse | [AnnoRefl processor](../third_party/AnnoRefl/parser/processor.py) | Builds general reflection metadata. `meta_framework` registers ScriptAsset, ScriptComponent and ScriptPropertyBag |
| Generate | [Project generator](../tools/script_codegen/generator.py) | Writes per-module native fragments and Luau declarations from the same parsed model |
| Link and install bindings | [Framework target](../engine/Framework/CMakeLists.txt) and [ScriptBridge](../engine/Framework/Script/ScriptBridge.cpp) | Compiles contributions into the host. Each environment installs its own registry before the VM is sealed |
| Analyze | [Test configuration](../test/engine/headless/CMakeLists.txt) and [analyzer](../tools/luau_analyze/main.cpp) | Resolves roots and selects the Game or Pipeline declarations from `build/msvc/Luau/manifest.json` |

The manifest tells the offline checker how to resolve imports. Runtime imports use the asset database and embedded modules. A successful type check alone cannot confirm that an asset GUID is registered. Generated files under `__generated__` and the machine-specific manifest are build products. Change their inputs and regenerate them.

## 9. Pipeline

See [Materials and render pipelines](materials_and_render_pipelines.md) for the current material lookup path and the proposed fullscreen and deferred rendering architecture.

[RenderGraphFacade](../engine/Framework/Script/Render/RenderGraphFacade.cpp) adapts the Pipeline VM to the renderer. A pipeline exports a table with `BuildGraph(self, rg)`. The [default pipeline](../builtin_assets/pipeline/default_pipeline.luau) describes resources and passes and finishes with `rg:Build(present)`. See the [render script reference](../docs/render_pipeline_scripts.md) for pass descriptors.

```mermaid
sequenceDiagram
    participant H as Framework
    participant P as Pipeline VM
    participant G as RenderGraph
    H->>P: BuildGraph(self, rg)
    P->>G: AddPass with ScriptFunction
    P-->>H: Build(present) and return
    Note over P: rg expires
    H->>H: EndPlay and BeginPlay
    loop Each frame
        G->>P: Execute pass with cmd
        P-->>G: Return
        Note over P: cmd expires
    end
    H->>G: Retire graph and release callbacks
```

The graph retains functions from the VM that built it. Builder and command proxies carry scope tokens. Saving a proxy in a closure cannot extend its validity. Missing `BuildGraph`, missing `Build` or a compilation failure prevents a valid graph from being returned. An uncaught execution error disables the affected pass callback. Game session changes leave the graph's environment intact.

## 10. Maintenance

| Symptom | First place to inspect | Regression test |
| --- | --- | --- |
| Two objects share a counter | Module locals versus fields on `self` | `script_system_test` |
| A relative import fails only in the engine | Registered asset path, source companion, caller path and GUID | `script_asset_test` |
| A peer is found but cannot be called | Init order, duplicate modules, running state and `Public` | `script_asset_test` |
| An Inspector edit disappears | Play state and [override storage](../engine/Framework/Script/Component/ScriptPropertyBag.cpp) | `script_asset_test` |
| A reflected member is missing | Type opt-in, member annotation, generated fragment and registry | `script_runtime_test` |
| A callback fails or a handle expires | Protected call traceback and owner lifetime | `script_pcall_test`, `script_runtime_test` |
| A render pass stops executing | Expired `rg` or `cmd`, callback diagnostic and graph retirement | `script_pipeline_test`, `default_pipeline_test` |
| Runtime and completion disagree | Environment, generated declarations and handwritten service signatures | `luau_analyze_game_scripts`, `luau_analyze_pipeline_scripts`, `luau_analyze_invalid_api` |

After following the [Windows setup](../docs/build_instructions/windows_msvc.md), run the following commands from the repository root. The [Linux guide](../docs/build_instructions/linux.md) covers the other native toolchain.

```powershell
cmake --preset msvc
cmake --build --preset msvc-debug
ctest --preset msvc-debug -R "script_|default_pipeline|luau_analyze" --output-on-failure
```

### Parallel execution is future work

Today all game components use one VM and the scene's serial Init and Tick queues. `script_benchmark_test` measures dispatch and proxy access costs. The current cache, handles and engine services assume serial use.

The proposed **execution group** would define which scripts share state. Default would share a common group. Named would share by explicit group name. Isolated would give a script a private logical environment even if two groups occupy one physical VM. ScriptSystem would map groups to VMs. The engine's unified task scheduler would schedule execution. VM identity alone would no longer suffice as the module-state boundary. Cross-group messaging, shared containers, engine access permissions and locking remain future work.
