## 1. Contact Scratch Initialization

- [x] 1.1 Add contact regression coverage with scratch pre-filled to non-zero values for invalid shapes/bodies, dead and kinematic bodies, zero inverse mass, invalid normals, separated contacts, and zero impulses; verify the tests define zero delta and zero flag expectations before the shader change.
- [x] 1.2 Add the seven-channel slot initializer beside `scatter_slot` and invoke it for both owned slots immediately after the count/capacity guards in position and velocity accumulation; verify the new early-return tests and existing contact, friction, restitution, and multi-substep suites pass on Vulkan and desktop WebGPU.
- [x] 1.3 Remove the counted-clear kernel, push structure, loader, dispatch helper, call sites, and `clear_entry_values.comp`; verify physics shader builds no longer produce or load that artifact and the reference scene records 120 fewer dispatches without changing multiplier lifetimes.

## 2. Per-Type Joint Color Tables

- [ ] 2.1 Replace the shared concatenated GPU tables with scene-owned per-type `FixedJointColorIds` and `HingeJointColorIds` buffers, uploading each type's id list once per color rebuild; verify empty, fixed-only, hinge-only, mixed, topology-change, and buffer-reallocation cases produce the exact expected per-type table contents.
- [ ] 2.2 Delete the cross-type base derivation (`hinge_ids_base` from the final fixed range) from the solver's per-color dispatch recording; verify fixed and hinge per-color dispatches carry only their own type-local offsets on Vulkan and desktop WebGPU.

## 3. Remove the Joint Sweep Path

- [ ] 3.1 Delete `joint_color_sweep.comp` and verify the shader build no longer produces its SPIR-V, WGSL, or interface-description artifacts on a clean WebGPU build.
- [ ] 3.2 Remove the sweep kernel load, pipeline, `JointSweepPush` with its size assertion, the sweep mode selection (`use_sweep`, `widest_color`, `joint_sweep_max_color_width`), and the sweep dispatch branch; verify the per-color joint loops are recorded unconditionally in the established fixed-then-hinge color order and the per-color shaders stay within 16 storage buffers.
- [ ] 3.3 Audit every enabled physics shader interface for the browser storage-buffer budget; verify none exceeds 16 and no higher device limit is requested.

## 4. Test and Example Re-Targeting

- [ ] 4.1 Repurpose the sweep/per-color equivalence test into a per-color joint regression keeping its fixtures (chain, mixed fixed/hinge, dead fixed descriptors, large color, kinematic anchor); verify at least 30 steps of the single remaining path pass on Vulkan and desktop WebGPU with an assertion that the scene actually moves and stays finite.
- [ ] 4.2 Re-target the finite browser joint smoke and the browser SPIR-V audit at the per-color kernels; verify explicit numerical pass/fail, no WebGPU validation error, and the 16-buffer pipeline contract on the per-color pipelines.
- [ ] 4.3 Update solver, shader, and CMake comments plus `docs/build_instructions/browser_webgpu.md` and the capacity test that describe the sweep, shared concatenated tables, or two-mode selection; verify all comments match the single-mode implementation.

## 5. Integration and Performance Verification

- [ ] 5.1 Run the standard Vulkan and desktop WebGPU Debug/Release builds and relevant physics suites, including the actuator stand regression; verify no solver-quality or cross-backend regression beyond accepted floating-point tolerance.
- [ ] 5.2 Measure the native Release reference scene; verify joint dispatches are `(fixed_colors + hinge_colors)` per position iteration and the dispatch count is approximately 1100 per step (the accepted trade-off, up from the interim 740 that included the sweep), record the remaining phase timings, and confirm no permanent performance-report files were added to the repository.
