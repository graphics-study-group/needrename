# script-component Specification

## Purpose

Define how Framework hosts script components, exposes scene objects and keeps the VM alive through component teardown.

## Requirements

### Requirement: Framework owns script startup and shutdown

Framework SHALL register a single ScriptSystem in the engine's manager after engine and application reflection registration, before scene activation. It SHALL install object bindings and behavior modules before script execution. Framework SHALL release all callback graphs and destroy all scenes before stopping the VM. Applications SHALL need no separate VM startup or shutdown calls.

#### Scenario: Application types are visible on first load
- **WHEN** a host supplies custom type registration during initialization and loads a scripted level
- **THEN** the first script can resolve those types and use its component and game object proxies

#### Scenario: Stop callbacks survive host shutdown
- **WHEN** Framework shuts down with live script instances in multiple scenes
- **THEN** each live instance receives its stop callback once while its VM is usable
- **AND** the VM stops after scene cleanup even if a caller retains the world allocation

### Requirement: Script components ride the existing component lifecycle

A ScriptComponent SHALL acquire and instantiate its asset during Awake using its scene's system, call OnStart at deferred Init when siblings are ready, call OnUpdate once per component tick in queue order and call OnStop before releasing a live instance. Framework SHALL add no per-frame script driver.

#### Scenario: Lifecycle mapping end to end

- **WHEN** a scene containing a script component is loaded, stepped for frames, then unloaded
- **THEN** the script instance receives start once, update once per frame in component order, and stop at destruction

#### Scenario: Editor stepping gates updates

- **WHEN** a host renders without stepping the scene (editor before play)
- **THEN** script update callbacks do not run, matching engine components' tick behavior

#### Scenario: Manual-loop hosts need no new calls

- **WHEN** a host that manually drives the existing tick queue (the physics app pattern) runs script components
- **THEN** script update callbacks run with no additional host-side calls

### Requirement: Script errors are contained per instance

A script error escaping any callback SHALL be reported with script name and location and SHALL disable only the offending instance until its scene reloads; the engine loop SHALL continue. Engine-level C++ exceptions remain governed by the frame-loop error boundary and are out of scope here.

#### Scenario: Failing update disables one instance

- **WHEN** one script instance's update callback throws on every frame
- **THEN** the first error is reported, that instance stops receiving updates, and other script instances keep updating

### Requirement: Module resolution covers engine and project scripts

`require` SHALL resolve a reserved engine prefix to VM-preloaded modules versioned with the engine (the script base class), and project paths to script assets through the asset database, with results cached per VM. Modules execute once per VM per asset.

#### Scenario: Engine base module requires without the asset database

- **WHEN** a script requires the engine base class module during Framework binding setup, before any asset database mount is used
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
