# Spec Delta

## MODIFIED Requirements

### Requirement: SceneDataManager owns the model matrices buffer

`SceneDataManager` SHALL uniquely own the model matrices buffer: it SHALL create it once, SHALL never replace the buffer object, and SHALL expose it so that the frame's producer can write into it. This SHALL be the only model matrices storage in the engine.

`SceneDataManager` SHALL NOT accept a forwarded model matrices buffer, and no setter for one SHALL exist. Physics SHALL NOT hold a reference to this buffer between calls, and scene set 0 binding 3 SHALL always point at it.

#### Scenario: The buffer exists before any producer runs

- **WHEN** the scene descriptor set is written for a frame in which no physics work has been produced
- **THEN** binding 3 points at the render-owned buffer
- **AND** binding 2 remains available for the split shadow sampler
- **AND** the buffer holds the identity matrices written at creation

#### Scenario: Identity is readable before any frame is submitted

- **WHEN** the model matrices buffer is read immediately after render-system creation
- **THEN** it holds the identity matrices written at creation
- **AND** no frame submission was required to make that content visible

#### Scenario: Initialization precedes any producer

That initialization SHALL be an initialization submission of its own: it SHALL be submitted and waited for before `SceneDataManager::Create` returns, and it SHALL NOT be left in the frame manager's deferred upload batch for a later frame to submit. A producer that writes the buffer after creation SHALL therefore remain the last writer when it completes, whether or not any frame has been submitted yet.

- **WHEN** a producer writes the buffer after creation and before any frame has been submitted
- **THEN** the buffer holds the producer's output once the producer's write completes
- **AND** the initialization does not overwrite the buffer afterwards

#### Scenario: Capacity grows on demand without moving the object

`SceneDataManager` SHALL size the buffer on demand through an element-count entry point, growing its storage in place when a larger capacity is requested, and SHALL start from an initial reservation so that early frames do not reallocate repeatedly. The buffer SHALL be initialized once at creation to identity matrices, so that a frame which produces nothing renders a wrong transform rather than reading undefined memory.

- **WHEN** the producer reports a rigid body slot count larger than the buffer's current capacity
- **THEN** the buffer's storage is reallocated in place to hold at least that many matrices
- **AND** the buffer object stays at the same address

#### Scenario: No forwarded buffer is accepted

- **WHEN** the engine is built and the assembly layers are inspected
- **THEN** `SceneDataManager` exposes no setter that accepts a model matrices buffer
- **AND** no code outside the render system assigns the model matrices buffer
