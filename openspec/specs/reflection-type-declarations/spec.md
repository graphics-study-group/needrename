# reflection-type-declarations Specification

## Purpose

The reflection parser emits Luau type declaration files so offline tooling (`luau-analyze`, language servers) can statically type-check scripts that consume reflected engine types. Declarations derive from the same parser pass as the runtime registration code, keeping the script-facing contract and the runtime registry in lockstep.

## Requirements

### Requirement: Parser emits per-module declaration files

The reflection generation for each module SHALL emit a Luau declaration file for that module's reflected types, into the module's generated code directory, regenerated under the same header/template dependency stamping as the runtime registration code, and written only when content changes (copy-if-changed).

#### Scenario: Declaration follows header edits
- **WHEN** a reflected header gains a whitelisted reflected method
- **THEN** the next generation run updates the module's declaration file with the new method's signature

#### Scenario: Unchanged content leaves files untouched
- **WHEN** a regeneration run produces declaration content identical to what is on disk
- **THEN** the declaration file is not rewritten and build tooling sees no dirty outputs

### Requirement: Declaration coverage matches the registry

Declarations SHALL cover every reflected class — its whitelisted fields with mapped types, its methods with parameter and return type signatures, and its base-class relationships — and every reflected enum as a union of its value names. Mapping from registered type names to Luau declaration types SHALL come from one centralized mapping table; types absent from the table SHALL fall back to a documented opaque placeholder that keeps strict-mode checking passing.

#### Scenario: Field and method coverage
- **WHEN** a declaration file is generated for a module
- **THEN** each reflected class's whitelisted fields and methods appear with mapped Luau types, and a derived class's declaration references its base class

#### Scenario: Enum declared as a string union
- **WHEN** a reflected enum type is declared
- **THEN** scripts referencing its values as strings type-check against a union of the enum's value names

#### Scenario: Unmapped type falls back explicitly
- **WHEN** a reflected member's type has no mapping-table entry
- **THEN** the declaration uses the documented opaque placeholder and a generation-time marker records the unmapped type

### Requirement: SDK consumers receive declaration output

The SDK reflection function (`needrename_add_reflection`) SHALL emit the same declaration files for consumer-designated reflected types, using the shipped parser and shipped type lists, with no engine source-tree access required.

#### Scenario: External component types get declarations
- **WHEN** an external project runs `needrename_add_reflection()` on headers declaring reflected component types
- **THEN** declaration files for those types are generated alongside the registration code, and the declarations reference engine base types recognized from the shipped type lists
