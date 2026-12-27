## Why

Components, frame pipelines and standalone tools all need Luau execution. The first implementation made EngineScript depend on Framework and asked each host to manage a process-global VM. This revision restores Framework as the composition layer and gives tools an independent runtime.

## What Changes

- Keep the vendored Luau toolchain, browser exception mode, host analyzer and SDK declarations. Provide an instance-owned ScriptSystem with modules, calls, references, errors and extensible reflection bindings.
- **BREAKING** Replace the in-development static ScriptRuntime entry points with standalone ScriptSystem ownership or Framework-managed access. Move component-facing C++ headers and registration into Framework. Update all in-tree callers together.
- Preserve source assets, importer and inspector behavior, existing Luau APIs, reflected type names and scene data. Let Framework supply object access and component behavior.
- Use the archived reflection metadata and declaration capabilities and depend on `introduce-framework-system-manager`. Coordinate the library dependency reversal with the graph facade and default pipeline changes.

## Capabilities

### New Capabilities

- `script-runtime` covers standalone execution, VM isolation, module caching, failures and browser behavior.
- `script-binding` covers generic reflection and host-provided bindings.
- `script-component` covers Framework bootstrap, scene access, lifecycle, class calls and benchmark coverage.
- `script-assets` covers serialized data, load-time checks, import and live editing.

### Modified Capabilities

- `module-target-naming` adds EngineScript and meta_script to the exported target families.
- `framework-module` establishes the private Framework-to-Script link and registration order.
- `asset-type-placement` separates source assets from scene-dependent properties.

## Impact

Affects engine modules, reflection generation, package exports, SDK samples, app registration, editor inspection and tests. Pipeline-specific bindings and host install policy belong to the two rendering changes. No new frame driver, bytecode format, hot reload or dynamic plugin loader is proposed.
