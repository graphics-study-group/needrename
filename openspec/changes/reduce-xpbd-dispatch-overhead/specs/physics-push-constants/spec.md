## MODIFIED Requirements

### Requirement: Physics constant parameters are push constants

Each physics shader that consumes per-dispatch constants SHALL declare its own minimal `layout(push_constant)` block containing only the fields it uses, and the C++ side SHALL record the matching value immediately before each dispatch. The following parameter groups SHALL migrate from SSBOs to push constants: `XpbdUniforms` (gravity + substep dt), `DummySolverUniforms`, `DetectorConfig` (contact margin), `ShapeSlotCount`, `GridConfig`, the CPU-written count buffers (`body_count`, `contact_count`, `shape_slot_count`, hinge/fixed joint counts), `ScanParams`, `RadixSortParams`, and the constant `ElemCount` values (`256`, `1`, `grid_total_cells + 1`). GPU-written buffers (e.g. `TotalAssignments`, `PairCount`, `CollisionCount`, atomic counters) SHALL remain SSBOs. In particular, element counts that are produced by an earlier GPU pass and consumed later in the same command buffer (e.g. `PairCount` in `CompactUnique`) SHALL stay SSBO-bound, because their value is not known at record time; the push-constant `copy_uint_push.comp` SHALL be used only where the element count is a CPU-known value.

**The joint color passes take their per-dispatch values from the push block.** Each per-color joint dispatch SHALL carry the number of joints entering that color, the color's start offset into its type's bucket index list, and the joint descriptor capacity as push-constant fields, so that one color's dispatch has no constant SSBO bound. The joint solve has exactly one dispatch mode (per-color), so no sweep constant block exists and no per-color ranges buffer is bound to the joint kernels: each dispatch knows its own color's range from the push block.

**Only the contact group had a per-iteration entry count, and the counted clear is removed.** The contact accumulate shaders now initialize the entry slots they own, so no per-iteration counted clear dispatch exists: neither a bound-buffer count form nor a push-count form is loaded, produced, or recorded. No other constraint type has an entry list, an entry count, an entry count buffer or a count source: joints are solved from their descriptors through the color bucket list, which carries no per-iteration count. No host-side write to GPU-visible memory occurs for any count.

**The live body count SHALL be supplied explicitly and SHALL NOT be read from a buffer's length.** The contact entry shader (`contact_entries.comp`) currently derives its bound on the alive-body set from `rigid_body_alive.v.length()`, i.e. from the buffer's allocated size. Under the capacity contract that size is capacity, not the live slot count, so the derivation is wrong: it either overruns the logical set or is bounded by an unrelated allocation. That shader SHALL take the body count as a per-dispatch value (its push-constant block) and SHALL use it as its guard, and no physics shader SHALL use a buffer's length as a logical bound. The entry shader SHALL therefore bind no body-count buffer at all: its per-body bound is a value, not a binding. `contact_entries.comp` SHALL likewise take the live shape slot count as a value rather than deriving it from `shape_bound_rigid_body.v.length()`.

#### Scenario: XPBD integrate pass receives gravity and dt
- **WHEN** `XPBDGpuSolver::GPUStep` records the force-integration dispatch
- **THEN** the shader reads gravity and substep dt from its push-constant block
- **AND** no `XpbdUniforms` SSBO is bound to the stage

#### Scenario: Clear and copy passes receive element counts as push constants
- **WHEN** `SpatialHashBroadDetector` records a clear or copy pass
- **THEN** the element count (1 or `grid_total_cells + 1`) is pushed as a scalar
- **AND** `memset_uint.comp` / `copy_uint_push.comp` read it from their `{ uint elem_count; }` push-constant block

#### Scenario: Shared memset shader uses one push-constant contract
- **WHEN** both `SpatialHashBroadDetector` and `RadixSort` record the shared `memset_uint.comp` shader
- **THEN** both push the same `{ uint elem_count; }` block layout

#### Scenario: GPU-written counts stay as SSBOs
- **WHEN** a shader reads a buffer that is written by another GPU pass (e.g. `PairCount`, `CollisionCount`, `TotalAssignments`, or the contact group's entry count)
- **THEN** that buffer remains a descriptor-bound SSBO
- **AND** `CompactUnique`'s flag/scatter/copy passes bind the GPU-written `PairCount` buffer as `ElemCount` in the SSBO variant of the shaders

#### Scenario: Copy passes with CPU-known counts use the push-constant variant
- **WHEN** `SpatialHashBroadDetector` records a copy pass with a CPU-known element count (`grid_total_cells + 1` or `1`)
- **THEN** it records `copy_uint_push.comp` and pushes the count as a scalar
- **AND** the `copy_uint.comp` SSBO variant remains only for GPU-written-count callers

#### Scenario: Joint entry counts travel in the push block

- **WHEN** the solver records a per-color joint dispatch
- **THEN** the number of joints entering that color travels in the push block, together with the color's type-local bucket offset and the descriptor capacity
- **AND** no joint entry count, entry list or count buffer exists, because joints are solved straight from their descriptors through the color bucket list
- **AND** no host-visible count buffer is bound for the joint group

#### Scenario: The single-workgroup joint sweep reads its color ranges from a buffer

- **WHEN** the solver initializes its joint pipelines
- **THEN** no single-workgroup sweep exists, so no color-range buffer is bound to any joint kernel
- **AND** the per-color dispatches read their own color's range from the push block instead

#### Scenario: No joint sweep push block exists

- **WHEN** the solver initializes its joint pipelines
- **THEN** no sweep constant block is declared, loaded, or asserted on
- **AND** no per-color ranges buffer is bound to the joint kernels

#### Scenario: The counted clear has one form per count source

- **WHEN** the solver's shader set is inspected
- **THEN** the counted entry-value clear has no form at all, because the accumulate invocations initialize their own slots
- **AND** neither a bound-buffer count form nor a push-count form exists

#### Scenario: The counted clear is not recorded

- **WHEN** the solver records a contact position or velocity accumulation pass
- **THEN** no counted entry-value clear dispatch precedes it, because the accumulate invocations initialize the slots they own
- **AND** neither the bound-buffer count form nor a push-count form of that clear exists

#### Scenario: Entry shaders take the body count as a value

- **WHEN** the solver records `contact_entries.comp`
- **THEN** the recorded push-constant block carries the live body count for that dispatch
- **AND** the shader guards its per-body work by that value
- **AND** it does not read `rigid_body_alive.v.length()` as the live body count
