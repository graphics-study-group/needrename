## Context

See proposal.md - Why. `XPBDGpuSolver` currently records a counted `ClearEntryValues` dispatch before every contact position and velocity accumulation. Its per-contact shaders then skip writes for every non-contributing guard, relying on that clear to make unread slots inert. Removing the clear therefore requires a write-semantics change in the accumulate shaders, not just deletion of solver calls.

The joint solver currently defines two numerically equivalent modes: one dispatch per color for all scenes, and one single-workgroup sweep for small scenes. The sweep was built to cut dispatch latency, but its binding-budget solution — one concatenated `fixed.ids || hinge.ids` table pair — is the only reason the per-color path's hinge indexing is derived across types (`hinge_ids_base = JointColorOffsets[fixed_color_count]`). Keeping two modes means maintaining that indirection for both. The per-color path is the architecturally clean one: per-type tables, per-type local offsets, no cross-type coupling.

This change follows `optimize-webgpu-submission-path` so its dispatch-count and timing measurements have a stable backend baseline.

## Goals / Non-Goals

**Goals:**

- Preserve the solver's constraint order and numerical behavior while eliminating redundant dispatch work in the contact path.
- Keep exactly one joint solve mode: per-color dispatches with per-type color metadata and local indexing.
- Verify the contact initialization and the per-color joint path through native and browser correctness paths.

**Non-Goals:**

- No reduction/sort algorithm redesign, global multi-workgroup barrier, persistent solver kernel, or elevated device limit.
- No change to substep, position-iteration, velocity-iteration, coloring algorithm, or large-color fallback policy.
- No coloring-guarantee upgrade (e.g. Misra–Gries bounded coloring); the existing greedy first-fit stays, and such an upgrade is a candidate for a later change.
- No requirement for bit-identical floating-point output across GPUs or dispatch implementations.
- No permanent performance tooling or universal millisecond target.

## Decisions

### D1. Each contact invocation initializes exactly the slots it owns

Add a slot-initialization helper beside `scatter_slot` in `xpbd_scatter.glsl`. It writes zero to the six linear/angular channels and the flag channel for one slot, using the existing channel-major capacity stride.

In both contact accumulate shaders, retain the collision-count and contact-capacity guards first. An invocation that owns a live contact then computes `slot_a` and `slot_b` and initializes both immediately, before shape/body validation or any other contact-specific early return. The existing constraint evaluation and scatter remain unchanged. A later scatter overwrites all seven channels for a contributing side; every early exit leaves two zero records.

The count/capacity guards may remain before initialization because slots at or beyond the published entry count are never read. Initialization must not touch contact lagrange, tangent-lagrange, or tangent-impulse records, whose lifetime remains one substep.

Remove `clear_values_kernel`, its loading, the push structure used only by that kernel, both `dispatch_clear_values` call sites, and `clear_entry_values.comp`. Do not add a replacement clear abstraction.

*Alternative: a fused multi-buffer clear.* Rejected because it retains dispatch overhead and another resource-layout contract without reducing the writes that accumulation already owns.

### D2. PhysicsScene publishes per-type color id tables

Keep `m_fixed_joint_colors` and `m_hinge_joint_colors` unchanged on the CPU. Replace the shared concatenated GPU tables with scene-owned `m_gpu_fixed_joint_color_ids` and `m_gpu_hinge_joint_color_ids`, exposed through `PhysicsGpuBuffers` as shared pointers. The per-color range tables stay CPU-side and reach the shaders through the existing per-color push constants; no GPU offsets table exists.

On `colors_rebuilt`, upload each type's id list into its own buffer from the corresponding CPU span. Reserve exact sizes, ensure grow-only GPU capacity, and upload once per table. An empty type keeps a valid one-element sentinel allocation. Rebuild and upload both tables after any Ensure reallocation.

*Alternative: keep the sweep and give each mode its own tables.* Rejected: two metadata layouts for the same data, one of which exists only to satisfy the sweep's binding budget, is the coupling this change removes.

### D3. Per-color indexing is local to each type

Fixed dispatches index `fixed_ids[color_offset + i]` with `color_offset = fixed_ranges[color]`. Hinge dispatches index `hinge_ids[color_offset + i]` with `color_offset = hinge_ranges[color]`. No base derivation from the other type's ranges exists anywhere: the `hinge_ids_base = gpu.fixed_joint_color_ranges[s.fixed_colors]` computation is deleted, and the per-color shaders are unchanged in behavior because they never read cross-type bases.

Both per-color shaders already bind exactly one ids buffer per type, so per-type tables restore their natural binding shape. Buffer counts stay within the browser's 16-storage-buffer budget without any concatenation.

### D4. Delete the sweep path end to end

Remove, in one coherent step:

- `joint_color_sweep.comp` and its produced artifacts (the build globs shader sources, so deletion removes it from the build).
- The `accum_sweep_kernel` member, its load, and its pipeline creation.
- `JointSweepPush` and its compile-time size assertion.
- The sweep mode selection (`use_sweep`, `widest_color`, and the `joint_sweep_max_color_width` config field) and the sweep dispatch branch, making the per-color loops unconditional.
- The concatenation upload path and the shared `JointColorIds`/`JointColorOffsets` buffers.

The joint solve then records `(fixed_colors + hinge_colors)` dispatches per position iteration, in the established fixed-then-hinge color order. For the reference scene with defaults (2 substeps × 50 position iterations, 1 fixed + 4 hinge colors) this is 500 joint dispatches per step; the sweep's 40 hinge dispatches return to 400 per-color dispatches and the full step goes from about 740 back to about 1100 dispatches. This regression is accepted: command processing dominates on both backends, and the removed mode's dispatch saving did not justify the architectural cost.

*Alternative: keep the sweep with per-type tables at 16 bindings.* Feasible (the sweep's alive-mask bindings are redundant and can be dropped), but rejected per the stated direction: one mode, no concatenated metadata, no sweep-specific barrier semantics to maintain.

### D5. Verify the remaining path, not the removed one

Land contact initialization first and run existing contact regressions with targeted early-out cases.

The former sweep/per-color equivalence test becomes a per-color joint regression: keep its fixtures (joint chain, mixed fixed/hinge, dead fixed slots, a color wide enough to exercise large-color handling, kinematic anchor) but drop the dual-mode comparison. The regression runs the single remaining path for at least 30 steps on Vulkan and desktop WebGPU and checks that motion actually occurs and results stay finite and stable. Retain the actuator stand regression as an end-to-end check.

The finite browser joint smoke keeps its mixed-joint fixture but targets the per-color kernels: explicit numerical pass/fail, WebGPU validation errors surfaced, and the 16-storage-buffer pipeline contract checked on the per-color pipelines rather than on a sweep.

In the reference scene, removing 120 clear dispatches and reverting the sweep's 40 hinge dispatches to 400 per-color dispatches gives about 1100 from the previous 1220 baseline. Treat that count as the explicitly accepted structural target; record native Release timings after the count is confirmed.

## Risks / Trade-offs

- [An early return bypasses slot initialization] → Place initialization immediately after count/capacity guards and test every invalid/dead/kinematic/zero-impulse path with scratch pre-filled to non-zero values.
- [Initialization accidentally resets substep multipliers] → Restrict the helper to the seven scratch channels and run friction/restitution regressions across multiple substeps.
- [Dispatch-count regression hurts frame time] → Accepted and documented (~1100/step). Command processing dominates; if it matters later, a well-defined large-scene path is a separate change, not a second mode living beside this one.
- [Per-type table rebuild leaves stale or partial data] → Upload complete per-type tables on every color rebuild, including after buffer reallocation, and test topology changes.
- [Removing the sweep changes numerics] → It cannot: the sweep was verified equivalent to the per-color path it replaces, so removing it restores the original per-color semantics exactly.
- [Native tests pass but the browser exceeds baseline limits] → Audit interface descriptions and run the finite browser smoke without requesting elevated limits.
- [Extra zero stores cost more than the removed clear] → The stores replace the same live-slot writes previously done by the clear; confirm the dispatch reduction and native phase timing before accepting the result.

## Migration Plan

1. Add contact initialization, remove the standalone clear, and verify contact numerical regressions and dispatch counts.
2. Replace the concatenated tables with per-type id tables and delete the cross-type base derivation; verify per-color behavior is unchanged on Vulkan and desktop WebGPU.
3. Delete the sweep shader, kernel, push block, mode selection, and dispatch branch; verify the build no longer produces sweep artifacts and per-color dispatches are unconditional.
4. Repurpose the equivalence test into a per-color regression, re-target the browser smoke and storage audit, and update comments and docs.
5. Run the standard Vulkan and desktop WebGPU suites, browser correctness, and native Release PhysicsApp measurement. Confirm the accepted ~1100 reference dispatches and no solver-quality regression.
