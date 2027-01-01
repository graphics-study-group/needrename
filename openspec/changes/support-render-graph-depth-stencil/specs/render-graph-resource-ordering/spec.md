# Spec Delta

## Purpose

Define which contents each pass observes and how the graph preserves those contents while scheduling and synchronizing GPU work.

## ADDED Requirements

### Requirement: Declaration order determines the value read

A pass reading a texture aspect or buffer SHALL observe the latest available version preceding it in declaration order. An initialized import provides an initial version. A later write SHALL NOT satisfy an earlier read. The graph SHALL reject unavailable reads before recording, identifying the pass, resource and affected aspect where applicable.

#### Scenario: An initial transient read has no producer

- **WHEN** a graph samples a new texture before a later clear or reads an unwritten transient buffer
- **THEN** compilation fails even if moving a later writer would make the read possible

#### Scenario: An import is read before an overwrite

- **WHEN** a pass reads initialized external contents before another pass overwrites them
- **THEN** the first pass observes the imported contents and its synchronization accounts for the declared incoming access

#### Scenario: An update reads and writes the same buffer

- **WHEN** a supported read-write use follows a producer and precedes a consumer
- **THEN** the update reads the producer's version and publishes the next version without a self-dependency

### Requirement: Scheduling preserves all conflicting uses

The compiled schedule and its synchronization SHALL preserve read-after-write, write-after-read and write-after-write hazards for every resource. Independent readers MAY execute without a mutual data dependency. Required layout transitions, queue dependencies and backend synchronization SHALL reflect the actual schedule and all relevant access roles.

#### Scenario: Two readers precede a replacement

- **WHEN** W1 writes, R1 and R2 independently read, W2 overwrites and R3 reads the same resource
- **THEN** R1 and R2 both see W1, W2 waits for both readers, and R3 sees W2
- **AND** this holds when the readers use different supported stages or queue affinities

#### Scenario: Consecutive writes cannot exchange positions

- **WHEN** two passes clear one target and a third samples it
- **THEN** the recorded writes preserve declaration order and the sample returns the second clear value

### Requirement: Attachment actions establish content validity

An attachment load or read-only use SHALL require available incoming contents. A clear SHALL initialize its aspect independently of the prior value. A discard at entry SHALL provide no defined previous value. Only a stored, defined result SHALL be available to later reads. A discarded result SHALL remain unavailable until a new definition.

#### Scenario: Clearing with tests enabled

- **WHEN** a first use clears depth and stencil before depth and stencil tests, or clears color before blending
- **THEN** the graph accepts the clear without a preceding producer and preserves synchronization for the tests or blending

#### Scenario: A discarded aspect is read

- **WHEN** a pass stores depth and discards stencil
- **THEN** a later depth-only read is allowed and a stencil load or test without reinitialization is rejected

#### Scenario: A stored attachment is loaded and updated

- **WHEN** a second pass loads and stores a prior color result while an intervening pass samples it
- **THEN** that sampler finishes before the update and a subsequent reader sees the updated result
