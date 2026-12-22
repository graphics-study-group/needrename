# Framework system access

`MainClass` owns a `SystemManager` for one engine run. The host thread registers
systems in dependency order and drives frame updates. Worlds, scenes and attached
components share the registry. Lower-level modules receive their dependencies
through their own APIs.

## Access

Look up systems by their registered public type. Include its full definition.
Hosts, scenes and attached components expose the same accessors.

| Accessor | Result |
| --- | --- |
| `GetSystem<T>()` | Borrowed reference. A missing service raises `std::logic_error`. |
| `TryGetSystem<T>()` | Borrowed pointer or `nullptr` for an optional service. |

For example, `host->GetSystem<WorldSystem>().GetMainSceneRef()` accesses the main
scene. A component can use `TryGetSystem<Input>()` for optional input.

## Lifetime

Register each public type once, after its dependencies. For example,
`Create<AssetDatabase, FileSystemDatabase>()` exposes the concrete database as
`AssetDatabase`. The manager owns the implementation. Borrows expire when the
system shuts down.

`MainClass::Initialize` registers engine and application types, then creates
`ScriptSystem`, Framework's `ScriptRuntime` bindings and `WorldSystem`.
Startup failures trigger shutdown.

Release host-owned graphs and widgets before calling `MainClass::Shutdown()`.
Keep the host alive through shutdown for handle resolution. The host releases
its installed graph, then stops systems in reverse registration order. Scene
teardown can therefore run script callbacks while the VM is live.
