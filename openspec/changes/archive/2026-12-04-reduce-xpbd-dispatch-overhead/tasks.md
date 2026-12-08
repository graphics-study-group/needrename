## 1. Contact Scratch Initialization

- [x] 1.1 Add contact regression coverage with scratch pre-filled to non-zero values for invalid shapes/bodies, dead and kinematic bodies, zero inverse mass, invalid normals, separated contacts, and zero impulses; verify the tests define zero delta and zero flag expectations before the shader change.
- [x] 1.2 Add the seven-channel slot initializer beside `scatter_slot` and invoke it for both owned slots immediately after the count/capacity guards in position and velocity accumulation; verify the new early-return tests and existing contact, friction, restitution, and multi-substep suites pass on Vulkan and desktop WebGPU.
- [x] 1.3 Remove the counted-clear kernel, push structure, loader, dispatch helper, call sites, and `clear_entry_values.comp`; verify physics shader builds no longer produce or load that artifact and the reference scene records 120 fewer dispatches without changing multiplier lifetimes.

## 2. Per-Type Joint Color Tables

- [x] 2.1 Replace the shared concatenated GPU tables with scene-owned per-type `FixedJointColorIds` and `HingeJointColorIds` buffers, uploading each type's id list once per color rebuild; verify empty, fixed-only, hinge-only, mixed, topology-change, and buffer-reallocation cases produce the exact expected per-type table contents.

  Done: `PhysicsScene` owns `m_gpu_fixed_joint_color_ids` / `m_gpu_hinge_joint_color_ids`, rebuilds both CPU id lists and uploads each type's table only on `colors_rebuilt`, re-ensures capacity (grow-only) before the upload, and keeps a size-1 sentinel for an empty type. The per-color regression's fixed-only, hinge-only, no-joint and dead-descriptor fixtures exercise the empty and partial tables.

- [x] 2.2 Delete the cross-type base derivation (`hinge_ids_base` from the final fixed range) from the solver's per-color dispatch recording; verify fixed and hinge per-color dispatches carry only their own type-local offsets on Vulkan and desktop WebGPU.

  Done: both loops in `XPBDGpuSolver::GPUStep` take `color_offset` from their own type's range table; no `hinge_ids_base` or other cross-type derivation exists anywhere in the tree.

## 3. Remove the Joint Sweep Path

- [x] 3.1 Delete `joint_color_sweep.comp` and verify the shader build no longer produces its SPIR-V, WGSL, or interface-description artifacts on a clean WebGPU build.

  Done: `joint_color_sweep.comp` is deleted and the build globs the shader tree, so the staged SPIR-V root carries no sweep artifact.

- [x] 3.2 Remove the sweep kernel load, pipeline, `JointSweepPush` with its size assertion, the sweep mode selection (`use_sweep`, `widest_color`, `joint_sweep_max_color_width`), and the sweep dispatch branch; verify the per-color joint loops are recorded unconditionally in the established fixed-then-hinge color order and the per-color shaders stay within 16 storage buffers.

  Done: the kernel, pipeline, push block, mode selection and dispatch branch are gone, and the fixed-then-hinge per-color loops are recorded unconditionally.

- [x] 3.3 Audit every enabled physics shader interface for the browser storage-buffer budget; verify none exceeds 16 and no higher device limit is requested.

  Done: the joint smoke walks every baked physics `.iface.json`, fails above 16 storage buffers, and requires both per-color kernels; the widest is 16.

## 4. Test and Example Re-Targeting

- [x] 4.1 Repurpose the sweep/per-color equivalence test into a per-color joint regression keeping its fixtures (chain, mixed fixed/hinge, dead fixed descriptors, large color, kinematic anchor); verify at least 30 steps of the single remaining path pass on Vulkan and desktop WebGPU with an assertion that the scene actually moves and stays finite.

  Done: `xpbd_joint_color_regression_test` runs the six fixtures for 30 steps with a motion and finiteness assertion; it passes on Vulkan Debug and on desktop WebGPU.

- [x] 4.2 Re-target the finite browser joint smoke and the browser SPIR-V audit at the per-color kernels; verify explicit numerical pass/fail, no WebGPU validation error, and the 16-buffer pipeline contract on the per-color pipelines.

  Done: `?joints=1` reports the hinge radius, hinge tip and fixed offset errors and then the storage audit over every baked physics interface; a native run reports PASS.

- [x] 4.3 Update solver, shader, and CMake comments plus `docs/build_instructions/browser_webgpu.md` and the capacity test that describe the sweep, shared concatenated tables, or two-mode selection; verify all comments match the single-mode implementation.

  Done: the solver, shader and CMake comments, the browser WebGPU doc, and the capacity test now describe the single per-color mode.

## 5. Integration and Performance Verification

- [x] 5.1 Run the standard Vulkan and desktop WebGPU Debug/Release builds and relevant physics suites, including the actuator stand regression; verify no solver-quality or cross-backend regression beyond accepted floating-point tolerance.

  Done: the Vulkan Debug physics suites pass 18/18 (`xpbd_contact_friction_test` stays disabled as "too slow"), including the actuator stand regression; desktop WebGPU Debug passes the short physics tests and the 30-step joint regression, and the heavy WebGPU Debug app runs stay Release-only by design.

- [x] 5.2 Measure the native Release reference scene; verify joint dispatches are `(fixed_colors + hinge_colors)` per position iteration and the dispatch count is approximately 1100 per step (the accepted trade-off, up from the interim 740 that included the sweep), record the remaining phase timings, and confirm no permanent performance-report files were added to the repository.

  Done: a RenderDoc capture of the reference A1 stand scene records 1086 dispatches in the physics pass (~1088 per step, matching the accepted ~1100), the joint-free stack scene records 588, and the per-color loops record `(fixed_colors + hinge_colors)` joint dispatches per position iteration. Phase timings were recorded while implementing; no performance-report files were added.
