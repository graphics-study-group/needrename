## Context

`AnnoRefl::Method` (`third_party/AnnoRefl/include/AnnoRefl/Method.h:15-47`) stores a type-erased call wrapper, the return type, constness, and a mangled name (`name + argc + typeid` concatenation, `utils.h:42-53`). Overload resolution therefore requires compile-time-typed arguments; `Type::m_methods` is protected with no enumeration API. The parser models full parameter types (`parser/reflection/Type.py:36-39`) but the generated registration code (`parser/template/registrar_impl`) discards them. See proposal.md for motivation.

## Goals / Non-Goals

**Goals:**

- Store and expose per-method parameter type metadata with zero change to existing lookup semantics, serialization, or generated-code call sites.
- Emit Luau declarations from the same parser pass, so the script-facing contract cannot drift from the runtime registry.
- Keep registration-side ordering constraints identical to today (base modules first).

**Non-Goals:**

- Any script binding, VM, or engine module — the consumer is the script-runtime change; this change is a pure prerequisite.
- Changing the mangled-key scheme, `Var`, `Field`, `Archive`, or serialization formats (archives stay byte-identical).
- Building/running `luau-analyze` itself (tool packaging belongs to the script-runtime change).

## Decisions

**D1: Parameter types as `std::vector<std::shared_ptr<const Type>>` stored on `Method`.**
The generated `AddMethod` call sites already resolve types via `GetType<T>()` for the return type; extending them to pass one `GetType<ArgT>()` per parameter reuses the existing registry path and lifetime model (same as `m_return_type`). Alternative rejected: storing type *names* as strings — forces a lookup at every consumer use and reintroduces ordering hazards.

**D2: Enumeration as an overload-group view on `Type`.**
`Type::GetMethods()` returns methods grouped by human-readable name (own + inherited, walking `m_base_type` the same way `GetField` does). The mangled-key internal storage is untouched; enumeration is an additional read view. Constructors registered under the `$Constructor<sig>` names stay excluded from enumeration (dynamic construction already has `CreateInstance`).

**D3: Emission via the existing mako template pipeline.**
One new template (`type_declarations`) rendered per module into `__generated__/meta_<module>/`, using the parser's copy-if-changed staging (`parser_main.py:39-49`) and registered in `parser.cmake`'s template dependency list (`:317-331`) so header or template edits retrigger generation automatically.

**D4: One centralized type mapping table.**
A single mapping (registered type name -> Luau declaration snippet: e.g. `glm::vec3` -> `vector`, `std::string` -> `string`, enums -> string unions, reflected classes -> `declare class`) lives in the template module. Unmapped types emit a documented opaque placeholder plus a generation-time warning marker, keeping strict-mode analysis passing while surfacing the gap. Alternative rejected: failing generation on unknown types — the reflected surface already contains types a first mapping pass will miss, and blocking regeneration would stall builds.

**D5: Overload policy for the future consumer is name + argument count.**
Enumeration groups overloads by name; the consuming script bridge will match by name and parameter count, coercing per stored parameter types. This change only guarantees the metadata suffices for that policy (verified by the dynamic-dispatch test); it does not build the dispatcher.

## Risks / Trade-offs

- [Registry lifetime for parameter `Type`s] -> identical lifetime model to return types today (`shared_ptr` held by `Method`); no new ownership path.
- [Regeneration churn across all modules] -> generated files change once at landing; copy-if-changed keeps subsequent no-op runs clean; serialized archives unaffected (metadata is registration-side only).
- [TypeScript-style declaration drift for hand-maintained mappings] -> the mapping table is the only hand-maintained surface; unmapped fallback keeps generation green and loudly marks gaps.

## Migration Plan

Land AnnoRefl runtime + parser changes first, regenerate all modules in one commit (verify byte-identical `.asset` fixtures load unchanged), then extend `needrename_add_reflection` for consumers. Rollback is reverting the regeneration commit; no on-disk data format depends on the new metadata.

## Open Questions

(none)
