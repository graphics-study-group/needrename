# physics-app

Delta spec for the physics app. Change: the app installs the engine's default pipeline (a builtin script asset) instead of building a graph in C++, and renders the graph `MainClass` owns.

## MODIFIED Requirements

### Requirement: CommitScene performs one-way commit

`CommitScene` SHALL, in order: flush the command queue; add and process init events (component Init/Awake, joint setup); flush physics (adaptor conversion + GPU buffer sync); ensure the render-owned model matrices buffer can hold the scene's rigid body slot count and produce model matrices into it once; install the frame pipeline — the level's own if it named a pipeline script, otherwise the engine's default via `MainClass::InstallDefaultPipeline()`; and set the freeze flag. After commit the simulation SHALL start paused.

The app SHALL render the graph `MainClass` owns (read through `MainClass::GetRenderGraph()` and `GetFinalColorAttachmentId()`), not a second graph of its own. The model matrices buffer SHALL be obtained from the render system; `CommitScene` SHALL NOT forward a physics-owned buffer, and the pipeline install SHALL take no model matrices argument.

#### Scenario: Commit sequence freezes and pauses

- **WHEN** `CommitScene` returns
- **THEN** all pending scene work is flushed, model matrices have been produced once, a frame pipeline is installed, the scene is frozen, and the simulation is paused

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
