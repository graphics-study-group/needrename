## Why

The runtime reflection registry keys methods by mangled names (`name + argc + typeid` concatenation) and `Method` stores only its return type: there is no public way to enumerate a type's methods or to resolve an overload from dynamically-typed arguments. The upcoming script system's generic proxy binding — and the offline Luau type declarations that let `luau-analyze` check scripts against engine APIs — both need per-method parameter metadata from one source of truth. The Python/libclang parser already models full parameter types in its AST (`third_party/AnnoRefl/parser/reflection/Type.py`); the information exists and is simply never emitted.

## What Changes

- `AnnoRefl::Method` gains stored parameter types (an ordered list of registry types), populated by the generated registration code.
- `AnnoRefl::Type` gains a method-enumeration API exposing methods — own and inherited — grouped by human-readable name, with per-overload parameter types, return type, and constness.
- The parser's generated registration code emits parameter type metadata for every registered method (mangled-key lookup semantics unchanged).
- The parser additionally emits Luau type declaration files (`.d.luau`) per module into `__generated__/meta_<module>/`, covering reflected classes (fields, method signatures, base classes) and enums (as string unions), regenerated under the existing header/template dependency stamps with copy-if-changed behavior.
- SDK consumers (`needrename_add_reflection`) receive the same declaration emission for their own reflected types.

## Capabilities

### New Capabilities

- `reflection-method-metadata`: runtime-enumerable per-method parameter/return type metadata on the reflection registry, sufficient for by-name dynamic dispatch without compile-time signature knowledge.
- `reflection-type-declarations`: parser-generated Luau type declarations for reflected types, kept in lockstep with the runtime registry by deriving from the same generation pass.

### Modified Capabilities

(none — `reflection-module`'s existing requirements (exported registry symbols, DLL-compatible generated code, per-module targets) remain satisfied unchanged; method metadata and enumeration are additive behavior covered by the new capabilities above.)

## Impact

- Code: `third_party/AnnoRefl` (`Method.h/.tpp`, `Type.h/.tpp`, parser `processor.py` / `reflection/Type.py`, mako templates under `parser/template/`, `parser.cmake` regeneration inputs); all per-module generated registration code (`engine/<Module>/__generated__/meta_*/`) regenerated.
- No engine module source changes; serialized archives stay byte-identical before and after (metadata is registration-side only).
- Registration-order constraint unchanged: parameter types must already be registered when a module registers its types (base-modules-first order already guarantees this).
- SDK: `cmake/needrenameReflection.cmake` consumers gain declaration emission; shipped parser/type-list artifacts unaffected.
- This change unblocks the script runtime change (generic proxy method dispatch) and its type-declaration tooling; it is a pure prerequisite with no user-visible behavior change.
