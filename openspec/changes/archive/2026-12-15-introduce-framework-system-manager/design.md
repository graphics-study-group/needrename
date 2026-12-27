# Design

## Context

`MainClass::Initialize` creates a world whose first Scene immediately calls back through the singleton for physics. The destructor clears runtime contexts before member destruction. A component can therefore lose services during teardown. The editor example also keeps shared pointers to individual systems. Moving members into an unordered container alone would preserve both hazards.

## Goals / Non-Goals

Framework remains the composition layer. Keep ordinary constructors, the existing per-host loops and public compatibility getters. Support linked native modules and the static browser build. Exclude runtime DLL unloading, automatic dependency sorting, concurrent mutation, global handle redesign and changes to ScriptRuntime in this change.

## Decisions

### D1. One manager per MainClass

Use a non-copyable, non-movable `SystemManager` under `engine/Framework/`. Provide typed `Create<T>(args...)`, `Get<T>()`, `TryGet<T>()`, `Contains<T>()` and idempotent `Shutdown()`. Creation and required lookup return references, optional lookup returns a pointer. Missing required lookup and duplicate creation throw `std::logic_error` with the type and lifecycle phase. Use optional lookup on destructor paths. Restrict mutation to the host thread.

Keep type-erased storage in Framework behind exported operations. Index entries by `std::type_index` for a complete, canonical public type under the existing common C++ ABI. Use type equality across modules. Per-DLL static counters, token addresses and bare hash values can collide or diverge. Verify an executable and a library using the same public header on native builds. Register FileSystemDatabase under AssetDatabase through a typed factory with the base conversion performed before erasure. Keep a single owner record and one registration per key.

### D2. Construction order expresses dependency lifetime

Keep an ordered sequence of successful registrations separate from the lookup index. Reject duplicate and reentrant creation before invoking a factory. Publish only after construction succeeds, with rollback if indexing fails. A startup guard in MainClass covers subsequent setup such as renderer creation, reflection, context publication and later extension binding. On failure it unwinds completed work and preserves the original exception. An isolated failed Create leaves earlier entries intact until the enclosing bootstrap rolls back.

MainClass owns platform setup, the device and the installed graph. Register optional window before device creation, then time, asset database and manager, compiler, renderer, optional GUI and input, physics, then world. Seed contexts when ready. Keep device lifetime through renderer and physics shutdown. Run engine reflection registration in its specified order before project loading. The later script change inserts application registration and ScriptSystem before world construction. This change keeps the existing host script calls working.

### D3. Separate logical shutdown from storage reclamation

Use an exclusive owner by default. Existing getters use the same shared control block as the corresponding compatibility entry. Avoid fabricating a second control block or a no-op deleter. A shared pointer extends allocation lifetime only. Callers must cease using a stopped system. New typed access borrows until shutdown.

Register optional non-throwing cleanup functions per entry for resources that must stop even with outside owners. In particular, empty every scene and its queues while the world is still discoverable, retire physics registrations, release GPU-backed state and GUI backends, and destroy the native window before SDL exits. Audit retained render, asset and window objects for dependent destructor work and move that work into idempotent close operations. Default destruction suffices for entries with no external owners or dependent teardown. No shared base or universal Update is needed.

Shutdown transitions from active to stopping to stopped. Freeze creation, drain submitted work, release the graph, then visit entries in reverse. Complete stop work while dependencies are visible, remove the current lookup and release its owner before the next entry. Clear RenderRuntime and AssetRuntime at their service boundaries, after dependent cleanup. Explicit host shutdown while MainClass is still held avoids weak singleton lookup during final destruction. Provide a safe destructor fallback and cover partial initialization, instant quit and repeated calls.

### D4. Scene supplies the lookup context

Pass a mandatory manager reference into WorldSystem and both Scene creation paths. Keep a non-owning link on each and disable world copy and move. Component forwards through its existing `m_scene`. A non-template accessor implemented out of line can break header cycles. Keep the manager out of reflected fields and constructor metadata. Use this route for scene physics, renderer components and app/example component consumers. Standalone systems receive their concrete dependencies directly. Ordinary host callers may keep using MainClass.

## Risks / Trade-offs

- A stale external owner can mask an incorrect stop order. Test delayed release after manager destruction with teardown counters and validation enabled.
- Calls through object handles still depend on the active world. Exercise cleanup with a live host and avoid global lookups in component destruction. Multi-world isolation remains separate work.
- Repeated typed queries add overhead. Measure the existing component benchmark before considering caches.

## Migration Plan

Land the manager and tests first, migrate the composition code and scenes together, then switch component callers. Keep the old script host path for this checkpoint. Verify windowed, headless, editor and SDK consumers. Revert the composition and caller migration together if ordering regresses. No asset migration or changes to serialized handles are involved.
