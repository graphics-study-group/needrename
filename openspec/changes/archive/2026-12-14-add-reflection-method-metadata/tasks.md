## 1. AnnoRefl runtime metadata

- [x] 1.1 Add parameter-type storage and accessors to `Method`, extend the registrar template to pass `GetType<ArgT>()` per parameter, and verify an AnnoRefl unit test reads back declared parameter types (order and identity) for a sample reflected class
- [x] 1.2 Add method enumeration to `Type` (own + inherited via base walk, grouped by human-readable name), and verify an enumeration test lists inherited methods and distinguishes same-name overloads by parameter types
- [x] 1.3 Add a by-name dynamic-dispatch test: resolve a method via enumeration, materialize arguments per the reported parameter types, invoke, and verify the result equals a compile-time-typed invocation; verify the serialization-marker constructor stays unenumerated

## 2. Parser declaration emission

- [x] 2.1 Add the `type_declarations` mako template with the centralized type mapping table, and verify the generated declaration for a spot-checked module matches its reflected surface (fields, method signatures, base classes, enums as string unions)
- [x] 2.2 Register the declaration output in `parser.cmake`'s template/dependency stamp set, and verify a reflected-header edit triggers regeneration while a no-op run leaves the declaration file untouched (copy-if-changed)
- [x] 2.3 Verify unmapped member types emit the documented opaque placeholder with a generation-time marker instead of failing generation

## 3. Engine-wide regeneration and SDK

- [x] 3.1 Regenerate all `meta_<module>` targets, and verify the full build plus `ctest` pass and existing `.asset` fixtures load with byte-identical serialized output
- [x] 3.2 Extend `needrename_add_reflection()` to emit consumer declaration files, and verify the `sdk_consumer` example generates declarations for its custom component types, with engine base types resolved from the shipped type lists
