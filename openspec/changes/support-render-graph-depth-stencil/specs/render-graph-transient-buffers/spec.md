# Spec Delta

## REMOVED Requirements

### Requirement: Transient buffers participate in ordering and hazard analysis

**Reason**: The old read-before-write scenario mandates reversing a dependency. The declared-order contract below rejects that graph.

**Migration**: Declare the buffer producer before the reader or import initialized data. Keep existing per-handle barriers.

## ADDED Requirements

### Requirement: Transient buffer hazards follow declared versions

Dependency ordering, hazard detection, and cross-queue dependency analysis SHALL treat a transient buffer identically to an imported buffer, driven by the access each pass declares on it. A transient buffer SHALL have no initialized contents before its first write.

#### Scenario: Write-then-read is ordered

- **WHEN** one pass declares a storage write on a transient buffer and a later-declared pass declares a storage read on it
- **THEN** the compiled graph orders the reading pass after the writing pass

#### Scenario: Read-before-write is rejected

- **WHEN** a transient buffer's earliest declared access is a read and a subsequent pass declares a write on it
- **THEN** compilation fails and identifies the reader and buffer, without reordering the writer

## MODIFIED Requirements

### Requirement: Graphs without transient buffers keep their behavior

A graph that declares no transient buffers and already follows the declared resource ordering and attachment validity rules SHALL compile and record as before, with pass order and recorded work unchanged, except that accesses declared on imported buffers now receive precise per-handle barriers in place of the previously collapsed single barrier.

#### Scenario: An existing graph is unaffected apart from barrier precision

- **WHEN** a graph built by an existing pipeline that never requests a transient buffer and already obeys those rules is compiled and recorded
- **THEN** its pass ordering and recorded pass work are indistinguishable from before the change
- **AND** each access it declares on an imported buffer is covered by that buffer's own barrier
