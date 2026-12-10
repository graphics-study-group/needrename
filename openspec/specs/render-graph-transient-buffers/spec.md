# Render Graph Transient Buffers Specification

## Purpose

Gives render-graph buffers the declare-and-forget lifecycle transient textures already have: a graph author declares a buffer with its usage and size, the compiled graph creates, owns, synchronizes, and destroys it — and every buffer a pass declares receives its own precise barrier instead of riding one collapsed global barrier.

## Requirements

### Requirement: Transient buffer declaration

`RenderGraphBuilder` SHALL provide a buffer request that records a declaration — a usage mask, a byte size, and a debug name — and returns a positive `RGBufferHandle` drawn from the same counter as all other graph resources, without creating any device object at declaration time. The declaration SHALL be fixed-size: this capability defines no resize or scale semantics for buffers. A requested handle SHALL be accepted by every pass-declaration entry point that accepts an imported buffer handle.

#### Scenario: Declaration allocates nothing

- **WHEN** a buffer is requested on a builder that has not yet compiled
- **THEN** the returned handle is positive and no device buffer exists for it yet

#### Scenario: Requested and imported handles stay distinct

- **WHEN** a graph requests one transient buffer and imports one external buffer
- **THEN** the two handles are distinct and distinguishable by sign

### Requirement: Compile-time materialization and graph ownership

Compiling the graph SHALL create exactly one device buffer per declaration, matching the declared usage mask, byte size, and name, and SHALL create it from the render system's allocator without the graph author supplying one. The compiled graph SHALL own every materialized buffer and SHALL destroy them when the graph is destroyed. A materialized buffer's contents SHALL be undefined until first written inside the graph; no content survives the graph.

#### Scenario: Every declaration materializes once

- **WHEN** a graph holding two buffer declarations is compiled
- **THEN** exactly two device buffers are created, each reporting its declared size and usage

#### Scenario: Destruction follows the graph

- **WHEN** a compiled graph that owns materialized buffers is destroyed
- **THEN** those buffers are destroyed with it and nothing else frees them

### Requirement: Pass bodies resolve buffers through the graph

A pass function SHALL resolve any buffer handle it declared usage on through the compiled graph. The graph SHALL return the materialized buffer for a handle it owns, the external buffer for an imported handle, and a null pointer for a handle it does not know.

#### Scenario: Resolution of each handle kind

- **WHEN** a pass body resolves a transient handle, an imported handle, and an unknown handle
- **THEN** it receives the materialized buffer, the external buffer, and a null pointer respectively

### Requirement: Transient buffers participate in ordering and hazard analysis

Dependency ordering, hazard detection, and cross-queue dependency analysis SHALL treat a transient buffer identically to an imported buffer, driven by the access each pass declares on it. A transient buffer whose earliest declared access is a read followed by a later write SHALL have that dependency pair reversed with a logged warning, matching the rule for transient textures.

#### Scenario: Write-then-read is ordered

- **WHEN** one pass declares a storage write on a transient buffer and a later-declared pass declares a storage read on it
- **THEN** the compiled graph orders the reading pass after the writing pass

#### Scenario: Read-before-write is reversed and reported

- **WHEN** a transient buffer's earliest declared access is a read and a subsequent pass declares a write on it
- **THEN** the graph logs a warning and orders the write before the read

### Requirement: Every declared buffer hazard receives its own barrier

For each buffer handle a pass declares an access on, the recorded command stream SHALL contain a buffer memory barrier whose stage and access masks derive from that handle's own previous and current declared accesses. Emission SHALL NOT collapse multiple handles into one barrier and SHALL NOT drop any handle's barrier. Imported and transient handles SHALL follow the same precise path. The global-access declaration (the null handle) SHALL remain a whole-scope memory barrier, emitted in addition to — not instead of — per-handle barriers.

#### Scenario: Two buffers carry two different barriers

- **WHEN** a pass declares an index read on one buffer and a storage write on another, each with a different previous access
- **THEN** the stream records two buffer memory barriers, each carrying its own handle's masks

#### Scenario: An imported buffer receives a precise barrier

- **WHEN** a pass declares an access on an imported buffer that entered with a declared previous access
- **THEN** the recorded barrier for that buffer derives its source masks from that previous access and its destination masks from the pass's declared access

#### Scenario: Global access remains global

- **WHEN** a pass declares a global access alongside uses of two distinct buffers
- **THEN** the stream contains one whole-scope memory barrier plus two per-handle buffer barriers

#### Scenario: A write-read chain is validation-clean

- **WHEN** one pass writes a transient buffer and a following pass reads it, recorded on Vulkan with validation layers enabled
- **THEN** the layers report no synchronization error for that chain

### Requirement: Backend scope of precise emission

Precise per-buffer barrier emission SHALL apply to the Vulkan backend. A backend whose interface derives ordering without per-resource barrier commands SHALL keep that ordering-only behavior unchanged.

#### Scenario: The ordering-only backend records no barrier commands

- **WHEN** the same graph recording is performed through the ordering-only backend
- **THEN** pass ordering is preserved and no per-buffer barrier commands appear in the recording

### Requirement: Graphs without transient buffers keep their behavior

A graph that declares no transient buffers SHALL compile and record as before, with pass order and recorded work unchanged, except that accesses declared on imported buffers now receive precise per-handle barriers in place of the previously collapsed single barrier.

#### Scenario: An existing graph is unaffected apart from barrier precision

- **WHEN** a graph built by an existing pipeline that never requests a buffer is compiled and recorded
- **THEN** its pass ordering and recorded pass work are indistinguishable from before the change
- **AND** each access it declares on an imported buffer is covered by that buffer's own barrier
