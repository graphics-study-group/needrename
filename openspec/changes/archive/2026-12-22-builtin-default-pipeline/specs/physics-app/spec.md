## MODIFIED Requirements

### Requirement: CommitScene performs one-way commit

`CommitScene` SHALL flush commands, process initialization events, flush physics, size and populate render-owned model matrices once, keep the level graph or install the builtin default, then freeze the scene and start paused. The app SHALL borrow the MainClass graph and present handle. No physics-owned buffer or model matrix argument SHALL be passed to installation.

#### Scenario: Commit sequence freezes and pauses

- **WHEN** `CommitScene` returns
- **THEN** all pending scene work is flushed, model matrices have been produced once, a frame pipeline is installed, the scene is frozen, and the simulation is paused
- **AND** the app reads `MainClass::GetRenderGraph()` and `GetFinalColorAttachmentId()` without owning a second graph

#### Scenario: The default pipeline is installed when the level names none

- **WHEN** `CommitScene` runs with no graph installed (the level named no pipeline script)
- **THEN** the builtin default pipeline's graph is installed and the app renders it
- **AND** a failed install is reported as an error rather than rendering a null graph

#### Scenario: A level's pipeline script wins

- **WHEN** the level installed a pipeline script while loading
- **THEN** `CommitScene` installs nothing and the app renders the level's graph

#### Scenario: Render graph is built without a model matrices argument

- **WHEN** the default pipeline builds its graph
- **THEN** it imports the render system's model matrices buffer itself
- **AND** no buffer argument is passed to the pipeline
