# script-runtime Specification

## Purpose

Define independent Luau execution for tools and engine hosts, including module, instance and failure isolation.

## Requirements

### Requirement: Standalone execution

A consumer linking EngineScript and its lower dependencies SHALL be able to compile source, load a module, create and release instances, call functions and read results without Framework, GameObject, Component, a project, window or GPU. Standalone scripts SHALL require no behavior base class or scene callbacks.

#### Scenario: Tool computes a value
- **WHEN** an installed consumer links EngineScript without the aggregate Engine target and calls a source module's addition function with 1 and 2
- **THEN** the result is 3 without creating MainClass, mounting assets or initializing a device
- **AND** EngineScript has no build, generated metadata or link dependency on Framework, Render, Physics, Rhi or ImGui

#### Scenario: Explicit instance ownership
- **WHEN** a host creates two instances of a module, mutates one and releases it
- **THEN** the other retains its own state and remains callable
- **AND** release invokes no implicit component callback

### Requirement: Per-VM state and module identity

Each ScriptSystem SHALL own its VM, sandbox, bindings, caches and live references. Hosts SHALL be able to preload modules and supply a resolver. Repeated loads of a resolved identity SHALL share a result within the VM. A missing resolver or failed load SHALL report a script error without invalidating other modules.

#### Scenario: Isolated hosts
- **WHEN** two systems preload different modules at the same name and the first is destroyed
- **THEN** the second still sees only its own bindings, cached values and valid references

#### Scenario: Load without a project
- **WHEN** a standalone script requires a preload twice and then requests an unknown module
- **THEN** the preload executes once, the unknown name is reported and subsequent valid calls succeed

### Requirement: Protected calls report failures

Compilation and execution failures SHALL identify the source and available location, return a failure to the caller and leave the VM able to execute the next call. Hosts control the response to a failed callback.

#### Scenario: Bad source and raised error
- **WHEN** a tool submits invalid syntax, then a function that raises, then a valid function
- **THEN** both failures are reported separately and the last function returns its result

### Requirement: The runtime operates identically on the browser build

The VM and bindings SHALL build and run under the Emscripten toolchain with the build's ambient native wasm exception handling, with the vendored Luau source carrying no exception-mode flags of its own that conflict with the ambient mode.

#### Scenario: Browser pcall smoke

- **WHEN** a browser build runs a script that raises and catches a script error through the VM's call boundary
- **THEN** the error is contained by the VM and the page continues running
