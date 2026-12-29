# Spec Delta

## REMOVED Requirements

### Requirement: Hosts install the default pipeline through one seam

**Reason**: The old level-precedence scenario conflicts with explicit host selection. The replacement retains the installation entry point, failure behavior and borrowed access.

**Migration**: Move the level choice to the host and check for an installed graph before requesting the default.

## ADDED Requirements

### Requirement: Hosts control the forward fallback

`MainClass::InstallDefaultPipeline()` SHALL resolve and build the builtin asset using Framework's managed ScriptSystem. Missing asset or VM, load, script or compilation errors SHALL log at critical level, return false and preserve the installed graph and present handle. A host SHALL request the forward fallback only if no graph is installed. MainClass SHALL own the graph and expose `GetRenderGraph()` and `GetFinalColorAttachmentId()` for borrowed access.

#### Scenario: A host installs the default

- **WHEN** a host calls `InstallDefaultPipeline()` after loading the builtin assets with Framework initialized
- **THEN** the default pipeline's compiled graph is installed, `HasRenderGraph()` is true, and `GetRenderGraph()` returns it

#### Scenario: Failure keeps the previous graph

- **WHEN** `InstallDefaultPipeline()` is called with the builtin mount absent, or with a pipeline script that throws
- **THEN** the previously installed graph keeps rendering, a critical message names the failure, and the call returns false

#### Scenario: An explicit host choice survives a request for a fallback

- **WHEN** a host with an explicitly installed graph loads a level and checks whether a default is needed
- **THEN** `HasRenderGraph()` remains true and the host skips the fallback

#### Scenario: The level cannot preempt the default

- **WHEN** a host loads a level without a graph and then requests the builtin default
- **THEN** no graph is installed until the explicit request and that request installs the forward script

#### Scenario: Nothing installed is reported, not crashed

- **WHEN** the frame loop runs with no graph installed
- **THEN** it reports at critical level that no render graph is installed and skips frames, without dereferencing a null graph
