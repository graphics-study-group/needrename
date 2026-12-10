## Purpose

Defines the Luau script runtime that hosts scripts and exposes the engine to them: VM lifecycle and ordering, the reflection-driven generic proxy, the component lifecycle mapping that keeps scripts inside the existing component machinery, error containment, module resolution, and C++-to-script invocation.

## ADDED Requirements

### Requirement: The runtime hosts one VM with ordered bootstrap and teardown

The script runtime SHALL host a single VM per engine instance, created after reflection type registration completes and before any scene loads, and destroyed after the world and its scenes are destroyed. Script code SHALL only execute between those points.

#### Scenario: Boot order guard

- **WHEN** the runtime is initialized after the engine's type registration and before scene load
- **THEN** reflected types are fully visible to scripts and script components instantiate on scene load

#### Scenario: Teardown allows OnStop

- **WHEN** a scene holding script components is destroyed while the VM is alive
- **THEN** each script instance's stop callback runs and the VM remains usable until the runtime is shut down after the world

### Requirement: Script components ride the existing component lifecycle

`ScriptComponent` SHALL participate in the existing component machinery without any new engine loop, hook, or per-frame system call: its synchronous activation acquires the script asset and instantiates the script instance; its deferred initialization (which runs once sibling components are ready) maps to the script's start callback; its per-frame tick maps to the script's update callback, invoked once per component per frame through the existing tick event queue; its destruction maps to the script's stop callback.

#### Scenario: Lifecycle mapping end to end

- **WHEN** a scene containing a script component is loaded, stepped for frames, then unloaded
- **THEN** the script instance receives start once, update once per frame in component order, and stop at destruction

#### Scenario: Editor stepping gates updates

- **WHEN** a host renders without stepping the scene (editor before play)
- **THEN** script update callbacks do not run, matching engine components' tick behavior

#### Scenario: Manual-loop hosts need no new calls

- **WHEN** a host that manually drives the existing tick queue (the physics app pattern) runs script components
- **THEN** script update callbacks run with no additional host-side calls

### Requirement: The reflection proxy exposes every registered type

Scripts SHALL reach all types in the reflection registry through a generic proxy: property reads and writes dispatch through per-access member metadata cached at metatable construction (no per-access registry lookup), every object access re-resolves the stored handle value and yields a dead-object result for stale handles, and writes through const-typed members are rejected.

#### Scenario: Property read and write through the proxy

- **WHEN** a script reads and writes a reflected member on a live component
- **THEN** the values round-trip through the engine type and the engine observes the write

#### Scenario: Stale handle is inert

- **WHEN** a script accesses a proxy whose underlying object has been destroyed or whose scene is gone
- **THEN** the access yields the dead-object result without crashing the VM

#### Scenario: Method call with dynamic arguments

- **WHEN** a script calls a reflected method with argument values
- **THEN** the call resolves an overload by name and argument count, coerces each argument per the method's registered parameter types, and returns the result

### Requirement: Script errors are contained per instance

A script error escaping any callback SHALL be reported with script name and location and SHALL disable only the offending instance (or pass) until its scene reloads; the engine loop SHALL continue. Engine-level C++ exceptions remain governed by the frame-loop error boundary and are out of scope here.

#### Scenario: Failing update disables one instance

- **WHEN** one script instance's update callback throws on every frame
- **THEN** the first error is reported, that instance stops receiving updates, and other script instances keep updating

### Requirement: Module resolution covers engine and project scripts

`require` SHALL resolve a reserved engine prefix to VM-preloaded modules versioned with the engine (the script base class), and project paths to script assets through the asset database, with results cached per VM. Modules execute once per VM per asset.

#### Scenario: Engine base module requires without the asset database

- **WHEN** a script requires the engine base class module during runtime initialization, before any asset database mount is used
- **THEN** the module resolves from VM preloaded state

#### Scenario: Project module resolves by path and caches

- **WHEN** two scripts require the same project script path
- **THEN** both receive the same module table and the module executes once

### Requirement: C++ invokes scripts by class name

C++ code SHALL be able to invoke a method on live script instances of a given script class by scanning the scene's script components (the established system-scans-components pattern) and calling through the runtime, with instances reporting their class name.

#### Scenario: Invoke by class name

- **WHEN** C++ invokes a method on all live instances of a registered script class
- **THEN** each instance's method runs and argument values cross faithfully

### Requirement: Drive overhead is measured and the upgrade trigger documented

The change SHALL ship a headless benchmark measuring per-frame script drive cost at multiple component counts and the cost of reflection-proxy member access, and the design SHALL document the condition under which the component-driven dispatch model is revisited.

#### Scenario: Benchmark runs headless

- **WHEN** the benchmark test instantiates dummy script components at two or more counts and steps frames
- **THEN** per-frame drive overhead and proxy access costs are recorded in the change's documentation

### Requirement: The runtime operates identically on the browser build

The VM and bindings SHALL build and run under the Emscripten toolchain with the build's ambient native wasm exception handling, with the vendored Luau source carrying no exception-mode flags of its own that conflict with the ambient mode.

#### Scenario: Browser pcall smoke

- **WHEN** a browser build runs a script that raises and catches a script error through the VM's call boundary
- **THEN** the error is contained by the VM and the page continues running
