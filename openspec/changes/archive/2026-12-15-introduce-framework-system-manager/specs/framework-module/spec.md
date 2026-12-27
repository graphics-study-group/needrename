## ADDED Requirements

### Requirement: Framework composes the built-in systems

`EngineFramework` SHALL own and export `SystemManager`. `MainClass` SHALL own one manager and explicitly compose the built-in services. Lower-level systems SHALL receive dependencies through their own APIs and remain independent of the manager. Existing host frame and stepping policies SHALL remain available.

#### Scenario: Framework starts a host
- **WHEN** a host initializes the engine
- **THEN** time, database, assets, shader compiler, renderer, physics and world are registered before use
- **AND** window, input and GUI remain absent in headless mode
- **AND** existing asset and render runtime accessors refer to the same live services

#### Scenario: Explicit frame control
- **WHEN** an editor renders without stepping or PhysicsApp steps without rendering
- **THEN** registration dispatches no extra component ticks, physics steps or render passes

### Requirement: Framework coordinates shutdown

`MainClass` SHALL stop dispatch and drain outstanding GPU work before releasing its graph, then stop managed systems. World cleanup SHALL precede retirement of the services it uses. Render resources and GUI SHALL be released while the device and any required window remain valid. Framework SHALL clear borrowed runtime pointers before their services become unavailable.

#### Scenario: Windowed exit
- **WHEN** the host ends a run with an installed graph
- **THEN** graph resources are released before the renderer, world cleanup can access physics and rendering, and the swapchain is gone before the window and SDL shut down

#### Scenario: Early exit
- **WHEN** startup exits before device creation or fails partway through setup
- **THEN** only initialized resources are drained and released, and accessors expose no stale services
