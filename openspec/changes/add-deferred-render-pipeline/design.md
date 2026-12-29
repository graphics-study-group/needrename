# Design

## Context

The default Luau script imports model matrices, schedules cascades, draws `Lit` and the skybox, dispatches the Bloom stage and optionally loads the final target for GUI. Both builtin opaque libraries already map `Lit` and `Shadowmap` to templates. The existing shadow helper needs a geometric normal even when the lighting normal is perturbed. The skybox template currently enables depth writes.

This design assumes the declaration and attachment rules of `support-render-graph-depth-stencil` and the generic draws and host selection of `add-scripted-fullscreen-passes`. See [the proposal](proposal.md) for scope.

## Goals / Non-Goals

Make one additional shipped graph usable with the same scene data and material instances. Keep the model list, pixel layout and lighting algorithms in assets. Establish a path for project shading models without an engine registry. Limit this iteration to opaque, single-sample rendering for the active view. Retain existing light limits and post-processing semantics. Performance superiority over forward rendering is not an acceptance criterion.

## Decisions

### Compose the frame in Luau

| Step | Reads | Writes and actions |
| --- | --- | --- |
| Shadow cascades | Imported model matrices | Reuse the existing per-slot cascade helper and diagnostic switches. |
| G-Buffer | Model matrices and object materials | Clear and store all color targets, depth 1 and stencil 0. Draw `GBuffer` once over the renderer list. |
| Deferred lighting | G-Buffer colors, raw depth, read-only depth/stencil, scene, active camera and declared shadow reads | Clear the R11G11B10UFloat HDR target to the host background. Draw PBR and Blinn-Phong fullscreen templates in the same scope. |
| Skybox | Loaded HDR and stored geometry depth | Use the existing far-depth skybox behavior in a separate scope compatible with its depth-write state. Preserve covered pixels. |
| Output | HDR followed by the completed final color | Reuse the compute post stage, then load and store the final target for an explicitly enabled GUI. |

Import the render-owned model buffer once and reuse the shadow handles returned by `AddShadowCascadePasses`. Declare graph reads wherever imported resources are consumed, including resources exposed through engine bindings. Retain fallback shadow handling for disabled or inactive slots. Keep `BuildGraph` as the whole-frame entry. Separate view construction from output composition with local Luau helpers where useful. Avoid a new engine-wide view API.

Each camera-dependent callback checks `UseActiveCamera`. Attachment clears still define the background without a camera. Size targets relative to presentation, compute dispatch dimensions from the current extent and guard partial workgroups. The existing forward compute-skip branch selects a final texture without a producer. For the new deferred branch, use a simple graphics copy or conversion into final color when compute is skipped. Do not introduce a dependency on discarded contents or a storage-capable HDR format.

### Route lighting by stencil (C1)

A material instance supplies parameters and a library. The renderer resolves `GBuffer` by tag using the mesh and runtime attachment formats. Materials with the same model can use different writers when they agree on the stored representation. The pipeline explicitly names one lighting template per configured model. No renderer traversal, per-instance material lookup or automatic template discovery occurs during lighting.

| State | G-Buffer writer | Fullscreen lighting |
| --- | --- | --- |
| Depth | Existing opaque test and write | No writes, no fragment depth rejection needed |
| Stencil comparison | Always | Equal |
| Reference | 1 for PBR, 2 for Blinn-Phong | Same as the paired writer |
| Read / write masks | `0x0F` / `0x0F` | `0x0F` / `0x00` |
| Fail / depth fail / pass | Keep / Keep / Replace | Keep / Keep / Keep |

Use matching front and back settings. Stencil zero leaves background untouched. A masked write preserves high bits set since the attachment clear. References 3–15 are available to projects using this convention. Each new model requires a compatible writer, reader, reference and explicit Luau draw. Different surface textures alone require no additional lighting draws. A single shader switching on model IDs would couple otherwise independent lighting programs. Explicit draws trade extra fullscreen work for independent shaders. An absent model can still incur a draw.

### Start with a measurable four-target layout

The table is a candidate for the builtin codec. The contract is agreement between producers and consumers, representable material parameters and measured quality. The engine only knows formats and views.

| Target | PBR payload | Blinn-Phong payload |
| --- | --- | --- |
| G0 · RGBA8 UNorm | Linear albedo after factor, metalness | Base texture times vertex color, spare |
| G1 · RGBA8 UNorm | Octahedral world shading normal in RG, roughness in B, spare | Specular RGB, spare |
| G2 · RGBA8 UNorm | Octahedral world geometric normal in RG, BA spare | Same normal for shading and bias, shininess encoded in BA |
| G3 · R11G11B10UFloat | Emissive contribution | Ambient color times base color |
| Combined depth/stencil | Device depth and model reference | Device depth and model reference |

Use a documented two-channel encoding for non-integer shininess, for example the bits of a positive half float. Verify extreme highlights, color ranges and normal precision before freezing the codec. Widen or repack fields if measured differences exceed the chosen tolerance. Write every output location and define spare components. Check simultaneous attachment limits and ensure all four formats can be rendered and sampled on both backends.

### Share shader behavior, retain the public include

Split scene and lights, camera, object transforms, screen coordinates and reconstruction into guarded includes. Keep `engine/interface.glsl` as the legacy umbrella with identical public declarations, set indices and push-constant offsets. Scene set 0 uses binding 0 for light data, 1 for the shadow array, 2 reserved for the split sampler and 3 for model matrices. Both `SceneDataManager` and the GLSL already use binding 3. Correct the outdated binding 2 statement in the matrix spec without moving a runtime binding.

Keep surface sampling separate from per-model lighting functions. Forward composes them directly, geometry encodes the evaluated surface, and the matching lighting shader decodes and lights it. Use set 2 for object inputs in geometry and pass inputs in lighting. Reconstruct position from pixel centers, raw device depth, current extent and the selected view and projection, accounting for the backend Y convention. Use exact texel loads, including the depth-only view. Keep shadow comparison sampling separate. Preserve the view-space cascade depth, geometric normal offset and existing light loops.

## Risks / Trade-offs

- Packing loses precision → establish numerical tolerances for test scenes before accepting image comparisons. Compare interior pixels separately from coverage edges and record both backends.
- The codec and stencil references form a shared asset contract → test mismatched routing with distinct colors and occlusion in both orders. Keep a reference table with the codec.
- A material lacking `GBuffer` cannot contribute to this opaque pass → document the required tag and test both builtin libraries. No implicit forward fallback in this iteration.
- Four targets and several fullscreen draws cost bandwidth → record target formats and draw counts. Defer model culling and bandwidth optimization until measured.

## Migration Plan

Keep the host default unchanged. Bake and stage the new shaders and sidecar before opting in. Run the same mixed scene in separate forward and deferred starts. Verify a project extension using an unused reference. Roll back by selecting the forward script at startup, preserving the scene and material instances.
