# Spec Delta

## MODIFIED Requirements

### Requirement: The facade exposes declaration and high-level commands only

Framework SHALL expose transient textures with fixed or relative sizing, transient buffers, external imports with prior access, and passes with affinity, access roles, attachments and load/store actions. Graphics callbacks SHALL support template-based fullscreen draws with named graph inputs. Scripts SHALL have no barrier, descriptor management, frame lifecycle or present-access APIs.

#### Scenario: Commands available during pass recording
- **WHEN** a script records a pass
- **THEN** it receives renderer-list drawing by tag, single-mesh drawing, fullscreen template drawing, blit, skybox, GUI composition and compute dispatch with string keys

#### Scenario: Script builds a multi-pass graph

- **WHEN** a pipeline script declares a transient color texture, a transient buffer, and two passes (a graphics pass writing the texture, a compute pass reading the texture and writing the buffer)
- **THEN** the compiled graph orders the passes, materializes the transient resources, and records cleanly with no barrier or descriptor APIs touched by the script

#### Scenario: Red-line surface is absent

- **WHEN** the facade's bound surface is enumerated
- **THEN** no barrier, descriptor-set, frame-lifecycle, or present-access entry point exists for scripts

## ADDED Requirements

### Requirement: Hosts select pipeline assets independently of levels

A host SHALL be able to choose a builtin or project pipeline script before initialization and install it once the asset mounts and script services are ready. Loading a level SHALL leave the installed graph and present handle unchanged, including when there is no graph. Levels SHALL ignore legacy pipeline fields on read and omit them on save.

#### Scenario: A project pipeline survives level transitions

- **WHEN** the host installs a mounted project pipeline and loads successive levels including one with a legacy pipeline reference
- **THEN** the graph and present handle remain the host's original pair and the legacy script is never installed

#### Scenario: A legacy level loads with no graph

- **WHEN** a host without a graph loads a level with an obsolete reference to a missing script
- **THEN** the level loads without resolving that reference and the host still reports no graph
- **AND** saving and reloading the level preserves its scene content and omits the obsolete field

## REMOVED Requirements

### Requirement: Levels select their pipeline script

**Reason**: Pipeline selection belongs to the host and must survive level transitions.

**Migration**: Move the script path or GUID from `LevelAsset::m_pipeline_script` into host selection before resaving old levels. Install the selected asset explicitly or use the builtin forward default.
