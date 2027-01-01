# Spec Delta

## REMOVED Requirements

### Requirement: CommitScene performs one-way commit

**Reason**: The previous commit contract gives a level control over the pipeline. The replacement preserves the one-way commit sequence while changing who selects the graph.

**Migration**: Explicitly install a custom graph in the host before commit or let commit request the default.

## ADDED Requirements

### Requirement: CommitScene performs one-way commit with the host's pipeline

`CommitScene` SHALL flush commands, process initialization events, flush physics, size and populate render-owned model matrices once, keep the host-installed graph or install the builtin default, then freeze the scene and start paused. The app SHALL borrow the MainClass graph and present handle. No physics-owned buffer or model matrix argument SHALL be passed to installation.

#### Scenario: Commit sequence freezes and pauses

- **WHEN** `CommitScene` returns
- **THEN** all pending scene work is flushed, model matrices have been produced once, a frame pipeline is installed, the scene is frozen, and the simulation is paused
- **AND** the app reads `MainClass::GetRenderGraph()` and `GetFinalColorAttachmentId()` without owning a second graph

#### Scenario: The default pipeline is installed when no graph is installed

- **WHEN** `CommitScene` runs with no graph installed
- **THEN** the builtin default pipeline's graph is installed and the app renders it
- **AND** a failed install is reported as an error and the app never renders a null graph

#### Scenario: The host's graph is retained

- **WHEN** the host already installed a pipeline before commit
- **THEN** `CommitScene` installs nothing and the app renders the host's graph

#### Scenario: Render graph is built without a model matrices argument

- **WHEN** the default pipeline builds its graph
- **THEN** it imports the render system's model matrices buffer itself
- **AND** no buffer argument is passed to the pipeline
