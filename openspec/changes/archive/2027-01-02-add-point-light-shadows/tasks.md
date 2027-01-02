# Tasks

## 1. Point range and additional light collection

- [x] 1.1 Add reflected, serialized `LightComponent::m_range` with default 10. Test a missing field, round-trip a custom range and switch types while preserving color, intensity, shadow flags and cascade settings.
- [x] 1.2 Separate directional role selection from additional light admission in `WorldSystem::UpdateLightData`. Test 16 mixed entries, a later directional holder, demotions, flagged points, unsupported spots and overflow without duplicates.
- [x] 1.3 Validate positions and ranges before admission. Test excluded values, both clamp limits, recovery and one diagnostic per state transition using scene-qualified handles.
- [x] 1.4 Add numeric additional-light packing in `SceneDataManager` and share it with the indexed setters. Test default range, replacement of an existing index, shrinking counts and clearing stale entries.
- [x] 1.5 Document the point range, intensity migration and effect of existing shadow flags. Check the documented defaults against the legacy scene fixture.

## 2. Finite illumination in both pipelines

- [x] 2.1 Extend the scene UBO and `scene.glsl` together, initially leaving point shadow slots disabled. Assert the original prefix, offsets 864, 1120 and 2656 and total size 2672. Extend `shadow_constants_test.cpp` for point limits and face parameters.
- [x] 2.2 Share additional light direction and attenuation between PBR and Blinn-Phong, removing camera translation from the Blinn direction. Bake Forward and Deferred variants to SPIR-V and WGSL and verify the reflected scene layout.
- [x] 2.3 Add calibrated unoccluded lighting probes in the headless pipeline tests. Verify the reference falloff at 1, 2, 5 and 10 units, finite results at the source, zero beyond range, camera translation and unchanged directional lighting in both models.

## 3. Projection, shadow assignment and editor feedback

- [x] 3.1 Implement six point views in `Render/Shadow`. Unit-test axis order, up vectors, near and far depths, guard coverage, backend UV orientation, invalid projections and finite matrices at the range limits.
- [x] 3.2 Allocate up to four contiguous slots in admitted order and pack matrices and slot indices before upload. Test zero through five requests, failed projections, the last layer, reordering by removal, type changes, repeated manual edits and scene replacement.
- [x] 3.3 Return allocation outcomes to Framework and expose them to the inspector by handle. Verify shadow overflow and light-list exclusion are distinct, warnings do not repeat and camera or brightness changes do not affect ownership.
- [x] 3.4 Add a point preset to `HierarchyWidget` and type-specific controls to `LightComponentInspector`. Check range 10 with shadows off, editable range without shadows, fifth-light promotion, retained cascade values, clamping feedback and unchanged directional controls.

## 4. Shadow resources and depth rendering

- [x] 4.1 Allocate the render-owned 512 × 512 × 24 depth array and a fully lit 24-layer fallback. Verify the full sampled view, single-layer attachment views, fallback layer 23 and stable resources across graph replacement.
- [x] 4.2 Add scene binding 4 and its WebGPU split sampler at 5. Prepare per-frame descriptor variants for both shadow families and extend `ShadowPassScope`. Verify initial bindings, model buffer growth, frame rotation and absence of sampled attachment conflicts on both backends.
- [x] 4.3 Extend the shared shadow vertex shader and register `PointShadowmap` in both builtin material libraries. Bake both targets and exercise directional indices 0–3 and point indices 4–27. Check a legacy custom library remains directional-only and document the opt-in tag.
- [x] 4.4 Record one point pass with a model matrix read and one eligible renderer list reused across every active face. Test 0, 6 and 24 rendering scopes, per-layer clears, disabled draws, empty casters and renderer opt-out. Confirm no bounds checks, camera selection or transform readback enter the draw path.

## 5. Graph scheduling and sampling

- [x] 5.1 Add `AddSceneShadowPasses` to Framework, the Luau facade and type declarations. Document the returned handles and legacy operations. Test import reuse, duplicate producer rejection, retention of the installed graph after failure and type-check the example.
- [x] 5.2 Select shadow bindings from producer availability and declared sampled reads for mesh, fullscreen and editor commands. Test two differently declared consumers in one graph, then a legacy directional-only graph with four point slots and no stale sampling.
- [x] 5.3 Switch both builtin scripts and `EditorRenderGraphBuilder` to the combined operation. Update `forward_pipeline_test.cpp` and `script_pipeline_test.cpp` to verify pass order, model matrix reads, both image reads, no shadow reads in GBuffer and unchanged post-processing options. Run the pipeline Luau analysis test.
- [x] 5.4 Add point visibility to `shadow.glsl` and the shared light helper using geometric bias and projected depth. Verify layer selection at axes, ties, edges and corners, near-plane fallback and the fourth slot with no directional light.
- [x] 5.5 Test both shadow skip flags after a shadowed frame in each pipeline. Compare with unshadowed direct lighting and verify the pass skip removes producers while the draw skip still clears active layers.
- [x] 5.6 Document the graph access rules, fixed storage, six-face cost and light position source. Mark the earlier CPU culling proposal as deferred in the implementation documentation and verify the example uses the combined helper.

## 6. End-to-end acceptance

- [x] 6.1 Run matched PBR and Blinn-Phong scenes in both pipeline orders with a nonzero camera slot, normal mapping and independent colored lights. Verify absolute shadow and falloff probes, fifth-light illumination and at least 99% surface agreement within 6/255 per RGB channel.
- [x] 6.2 Exercise moving lights, changed ranges, moving or removed blockers, offscreen casting, face seams, slot reassignment and level replacement. Capture evidence that all active faces refresh every frame and no old shadows persist.
- [x] 6.3 Extend the physics offscreen coverage with an offset child of a moving GPU body. Compare visible and shadow poses in the same frame. In the editor, check playing and stopped poses and confirm Scene and Game share one six-face update per assigned point.
- [x] 6.4 Run the relevant native tests and Vulkan and WebGPU validation paths across resize, graph rebuilds and frame rotation. Record backend results, representative captures, directional regression checks and measured face and draw counts for zero, one and four assigned points against the baseline of six submissions per eligible single-draw caster per assigned point.
