# Framework system access

MainClass owns a SystemManager for one engine run. It creates dependencies first and stops systems in reverse registration order. Only the host thread may mutate the registry. Registration does not schedule frame updates.

## Choosing an accessor

- Components call `GetSystem<T>()` for required services and `TryGetSystem<T>()` for optional services such as input. Both follow the component's current Scene. An import scene shares the manager but keeps rendering and physics disabled.
- Hosts use the same accessors on MainClass. Include the complete public definition of T. For example, request AssetDatabase even when its implementation is FileSystemDatabase.
- Lower modules receive individual dependencies through their own APIs. Keep Framework types and registry queries out of those modules.

## Lifetime

A manager accepts each public type once. Missing required services and duplicate registrations throw `std::logic_error`. A failed constructor publishes nothing. MainClass rolls back startup on an exception. A standalone manager also unwinds on scope exit.

SystemManager exclusively owns every registered object. Replace dedicated getters such as `host->GetWorldSystem()->GetMainSceneRef()` with `host->GetSystem<WorldSystem>().GetMainSceneRef()`. Use `host->TryGetSystem<SDLWindow>()` for a nullable window. Rebuild SDK clients after migration. Release dependent resources before calling `MainClass::Shutdown()`, then discard any retained system pointers without using them. Shutdown is idempotent and the destructor provides a fallback. Keep the MainClass owner alive through explicit shutdown when teardown needs global handle resolution.

Register a system after everything its teardown needs. Use `Create<AssetDatabase, FileSystemDatabase>()` to register an implementation under an interface. Destruction always uses the concrete type. Supply a non-throwing third template argument only for work needed before removing the registration, such as clearing runtime bindings. Ordinary destructors can still query earlier dependencies. System references and registry keys are runtime context and never belong in a scene archive.

MainClass registers ScriptSystem and Framework script bindings after the application type callback. WorldSystem is created last so scene teardown can still run script callbacks. Release host-owned graphs and widgets before shutdown. MainClass releases its installed graph before retiring the world, bindings and VM.
