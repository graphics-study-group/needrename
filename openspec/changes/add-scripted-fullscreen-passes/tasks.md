# Tasks

## 1. Reusable graphics draws

- [x] 1.1 Confirm the stage 1 ordering and read-only attachment fixtures pass before relying on their behavior. Use a small color-only test to isolate the new template path.
- [x] 1.2 Share shader loading, reflection and graphics variant creation with `MaterialLibrary`. Test distinct templates and rendering signatures plus a repeated compatible draw that reuses its pipeline.
- [x] 1.3 Record a vertex-index fullscreen triangle without a mesh or material instance. Check a color-only readback and two masked draws in one rendering scope with a single initial clear.
- [x] 1.4 Bind compatible scene, camera and reflected pass layouts with the existing draw-constant convention. Verify a nonzero camera index, shadow inputs, a template without a material UBO and WebGPU binding slot compatibility.
- [x] 1.5 Use the active render area for viewport and scissor defaults across fullscreen, mesh, renderer-list and skybox commands. Verify full coverage at two offscreen sizes with a different presentation extent.

## 2. Script command and resource validation

- [x] 2.1 Expose `DrawFullscreen` through the scoped graphics callback and share named handle decoding with `Dispatch`. Verify sampled image and buffer values by readback and keep the default Bloom dispatch passing.
- [x] 2.2 Check pass declarations, resource ownership, reflection and template compatibility. Add negative cases for undeclared, invalid, missing, unknown or mistyped inputs, wrong attachments, expired commands and compute scopes.
- [x] 2.3 Resolve current views at recording and retain bindings through GPU completion. Verify multiple draws, resize and retirement while frames are in flight without descriptor reuse errors.
- [x] 2.4 Update `RenderPipeline.d.luau` including `color_attachments` and the command table. Add positive and negative analyzer fixtures and verify runtime and declaration parity.
- [x] 2.5 Document graphics inputs and attachment outputs alongside compute in `docs/render_pipeline_scripts.md`. Run the documented offscreen fixture and verify callback failures stay contained to the affected pass.

## 3. Host selection and migration

- [x] 3.1 Inventory references to `m_pipeline_script` and record their host-side replacements. Remove the reflected field and load-time installation. Verify camera and skybox restoration, missing legacy GUID handling and a clean save/load round trip.
- [x] 3.2 Exercise builtin and mounted project choices through `MainClass` after Framework setup. Verify an unselected host uses the forward default and an explicit failure preserves the previous graph and final handle.
- [x] 3.3 Update PhysicsApp commit, examples and windowed host setup where they rely on level selection. Verify both a preinstalled graph and the default path, model buffer readiness, paused startup and failure reporting.
- [x] 3.4 Replace level precedence assertions in `script_pipeline_test` and `forward_pipeline_test`. Verify transitions between levels with and without an installed graph and that shutdown releases callbacks once.
- [x] 3.5 Update the host setup guide and Wiki with the old-level migration before resave. Check all documented paths resolve and flag the obsolete per-level wording in the scripting spec purpose for cleanup when the change is integrated.

## 4. Integration

- [x] 4.1 Run a mounted project script with two offscreen fullscreen draws, a resize and a level transition on Vulkan and WebGPU. Record expected pixel values, validation output and graph identity.
- [x] 4.2 Re-run the forward frame with GUI on and off, diagnostic switches and a failed pipeline replacement. Confirm the original present path and callback lifetime still work.
