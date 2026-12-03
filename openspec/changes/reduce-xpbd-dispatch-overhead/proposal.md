## Why

The reference PhysicsApp issues about 1220 XPBD dispatches per step, and GPU measurements show that both backends are dominated by command processing rather than shader arithmetic. Two dispatch sources remain: the per-iteration contact scratch clear, and the joint solve's per-color dispatches.

The joint solver currently runs two modes: one dispatch per color, and a single-workgroup sweep that walks every color in one dispatch. The sweep saves dispatch latency, but to fit the browser's 16-storage-buffer budget its color metadata is stored as concatenated `fixed.ids || hinge.ids` tables, while the per-color mode's indexing is derived from that concatenation (`hinge_ids_base = JointColorOffsets[fixed_color_count]`) even though the per-color shaders are a different architecture. Maintaining two modes therefore pollutes the joint color architecture for both of them.

This change removes the sweep path entirely and keeps only the per-color path. The color metadata reverts to simple per-type tables with local indexing, and the sweep shader, its mode selection, and its concatenated tables are deleted. The accepted trade-off is a higher dispatch count: joint solves go from one dispatch per iteration to one dispatch per color per iteration, which raises the reference scene from about 740 back to about 1100 dispatches per step. Command processing remains the dominant cost, and the simpler single-mode architecture is worth this regression.

## What Changes

- Initialize each contact entry slot at the start of its position or velocity accumulate invocation, preserve the existing guards and scatter behavior, and remove the standalone per-iteration `ClearEntryValues` shader and dispatches.
- Remove the single-workgroup joint sweep path: delete `joint_color_sweep.comp`, the sweep kernel load, `JointSweepPush`, the sweep mode selection (`use_sweep` / `joint_sweep_max_color_width`), and the sweep dispatch branch. Only the per-color joint path remains.
- Revert the shared concatenated color tables to per-type tables: scene-owned `FixedJointColorIds` and `HingeJointColorIds` buffers with per-type ranges passed by push constant. Per-color shaders index each table locally with no cross-type base derivation.
- Keep color assignment, color order, substep/iteration counts, and constraint math unchanged; ordinary floating-point variation is acceptable, but reduced solve quality is not.
- Keep 16 storage buffers as a hard browser constraint for every enabled physics shader; do not request a higher device limit.
- Repurpose the sweep/per-color equivalence test into a per-color joint regression keeping its scene fixtures, and re-target the browser joint smoke and storage-buffer audit at the per-color kernels.
- Accept approximately 1100 dispatches per step in the reference scene (from about 1220 before the contact-clear removal, up from the interim 740 that included the sweep), and do not use an absolute frame-time threshold as a portable acceptance gate.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `xpbd-contact-solve`: Per-iteration contact scratch is initialized by each accumulate invocation rather than by a standalone counted-clear dispatch; non-contributing and skipped slots retain zero contribution semantics.
- `xpbd-joint-color-solve`: Fixed and hinge color metadata is published as per-type GPU id tables consumed by the per-color kernels; the single-workgroup sweep mode and its concatenated tables are removed.
- `physics-push-constants`: Remove the sweep constant block; per-color joint constant blocks keep their existing layout with per-type local offsets.
- `physics-gpu-shaders`: Remove the standalone contact scratch-clear artifact and the joint sweep artifact; require browser-compatible binding counts on all remaining physics shaders.

## Impact

- Contact solve and shader initialization: `engine/Physics/Solver/XPBDGpuSolver.cpp`, `accumulate_contact_position.comp`, `accumulate_contact_velocity.comp`, `xpbd_scatter.glsl`, and the removed `clear_entry_values.comp` path.
- Joint color ownership and upload: `engine/Physics/PhysicsScene.h`, `engine/Physics/PhysicsScene.cpp`, and the GPU buffer views consumed by the solver.
- Joint shaders and build registration: the deleted `joint_color_sweep.comp`, the unchanged per-color accumulate shaders, and `engine/Physics/CMakeLists.txt`.
- Existing headless physics tests, the repurposed per-color joint regression, actuator regression coverage, and the finite browser joint smoke.
- No higher WebGPU device limits, new third-party dependencies, RHI API changes, coloring-algorithm redesign, reduction/sort redesign, or permanent performance-analysis framework are introduced.
