## MODIFIED Requirements

### Requirement: Joint colors are published as a bucket index list

The scene SHALL keep independent fixed and hinge CPU color buckets and SHALL publish their GPU metadata as two per-type id tables: a `FixedJointColorIds` array and a `HingeJointColorIds` array. Each table SHALL contain only its own type's alive joint ids, and SHALL be rebuilt and fully re-uploaded from its CPU bucket whenever joint colors are rebuilt, and SHALL NOT be rebuilt on a frame in which no coloring input changed. Per-color ranges SHALL remain CPU-side data carried to the shaders through per-color dispatch constants; there SHALL be no GPU color-offsets table.

Within each joint type, a color's joints SHALL occupy a contiguous slice and each alive joint SHALL appear exactly once. Joint descriptor arrays SHALL NOT be reordered, and within a color the index array SHALL preserve joint slot order.

There SHALL be no cross-type index derivation: fixed color ids SHALL be indexed from the start of the fixed table and hinge color ids from the start of the hinge table, each with its own type-local color offset. No shader or host code SHALL derive a base offset for one type from the other type's color ranges.

The joint solve SHALL have exactly one dispatch mode: one dispatch per color per position iteration, in the established fixed-then-hinge color order. A single-workgroup sweep mode SHALL NOT exist.

#### Scenario: Every alive joint appears exactly once

- **WHEN** fixed and hinge color tables are rebuilt
- **THEN** each per-type ids table contains every alive joint of its type exactly once
- **AND** each table's per-color ranges are its own CPU bucket's ranges in the same order

#### Scenario: A joint's slot id is stable across a rebuild

- **WHEN** the color tables change because a joint was added or disabled
- **THEN** every remaining joint keeps its slot id in the scene's joint arrays
- **AND** only its index in its type's color ids table can change

#### Scenario: Disabled joints are excluded

- **WHEN** a joint is disabled and the color tables are rebuilt
- **THEN** the joint's slot id does not appear in its type's ids table
- **AND** no dispatch can reach it

#### Scenario: Per-type indexing is local

- **WHEN** the solver records a fixed or hinge per-color dispatch
- **THEN** its color offset is that type's own range value for the color
- **AND** no dispatch constant or shader computation references the other type's ranges

#### Scenario: One dispatch per color per iteration

- **WHEN** the solver records a position-iteration joint pass for a scene with `Cf` fixed colors and `Ch` hinge colors
- **THEN** it records `Cf + Ch` joint dispatches for that iteration
- **AND** no single-dispatch sweep path is loaded, selected, or recorded

#### Scenario: Unchanged topology does not rebuild

- **WHEN** a frame changes no joint's alive flag, body ownership or body kinematic flag
- **THEN** the color assignment and both id tables are reused rather than recomputed or re-uploaded

## REMOVED Requirements

### Requirement: A single workgroup may sweep all colors in one dispatch

**Reason**: The sweep path is removed entirely. Its concatenated `fixed.ids || hinge.ids` color metadata existed only to fit the sweep into the browser's 16-storage-buffer budget, and it forced cross-type base derivation onto the per-color path as well. Keeping only the per-color mode restores per-type tables and local indexing for both types.

**Alternative**: Per-color dispatches remain the sole joint solve mode; the dispatch-count cost is accepted. If dispatch latency becomes critical again, a well-defined large-scene path is a separate change with its own metadata contract, not a second mode beside this one.
