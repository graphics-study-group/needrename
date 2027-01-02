# Design

## Context

See [the proposal](proposal.md) for the behavior change. `WorldSystem::UpdateLightData` currently discards flagged points, while unflagged points share a 16-entry array with extra directional lights. `SceneDataManager::SetLightPoint` is a stub. Both builtin Luau graphs call `AddShadowCascadePasses`. The C++ editor graph independently schedules shadows for two views. The PBR and Blinn-Phong includes already serve both geometry and fullscreen lighting.

Three existing contracts need explicit reconciliation.

- The directional spec reserves the only shadow role for directionals and rules out point shadows. The editor assumes the same global role. The deltas scope those rules to directional cascades and separate renderer eligibility by material support.
- The implemented, unarchived `add-deferred-render-pipeline` moves model matrices to scene binding 3. The older published model matrix spec still mentions binding 2. Use the implemented layout and its pending delta, preserving binding 2 for the split directional sampler. Leave buffer ownership and pipeline selection with their existing changes. The structural delta here targets only the additional shadow work.
- The CPU culling section and related milestones in `docs/point_light_shadows.md` are superseded for this change. A GPU-driven renderer can have only a local offset on the CPU. Treating that offset as a world transform could silently drop a shadow.

## Goals / Non-Goals

**Goals**

- Make selection deterministic and independent of graph lifetime, camera and physics readiness.
- Allow the existing model matrix producer and light upload to run once per frame. Share shadow data across lighting consumers without ever sampling a writable attachment.
- Isolate range attenuation, shadow production and shadow reception so each stage can be tested independently.

**Non-goals**

- No CPU or GPU spatial culling, bounds generation, per-face visibility lists, GPU readback, shadow caching, static baking, light clustering or atlas allocator. Ordinary renderer eligibility checks and shader range tests remain.
- No spot lights, independent point shadow distance, photometric conversion, directional quality changes or G-Buffer extensions.
- Light positions still come from the GameObject world transform. Synchronizing a light parented to a body whose pose exists only on the GPU is separate work. Mesh casters already have a GPU transform path and must use it here.

## Decisions

### 1. Resolve illumination first, then assign point shadows

Add reflected, serialized `LightComponent::m_range{10.0f}` and preserve the existing `m_cast_shadow` default. Only the editor's new point preset starts with shadows off. Keep stored values on type switches. Apply the [range and invalid-input rules](specs/point-lighting/spec.md) when collecting lights.

1. After queued changes are visible, `WorldSystem` reserves the first flagged directional and keeps `GetShadowCastingLight()` directional. Traverse in component creation order. Preserve demoted directionals in sequence with unflagged directionals and valid points. Exclude unsupported spots and invalid points before truncating to 16 additional entries. A full list must never prevent selecting a later directional holder.
2. Pass a numeric `span<const AdditionalLight>` to `SceneDataManager::SetAdditionalLights`. Rebuild the active slots and packed fields from empty state before `UploadSceneData`. For each requesting point in the admitted list, allocate the next slot only after six valid matrices are available, stopping at four. Return a result per input. Every point contributes through the additional list exactly once. A separate list of four shaded lights would change the illumination budget and risk duplicate contributions.
3. Map results back to scene-qualified `ComponentHandle` values in Framework. Distinguish disabled, assigned, invalid, failed projection, excess additional lights and excess point shadows, with a separate clamping notice. Log transitions once and clear state on scene replacement. The inspector reads these results, avoiding a second ranking algorithm. Never retain component pointers across scene changes.
4. Keep manual render callers working. `SetLightPointNonShadowCasting` uses the default range. Define the existing `SetLightPoint(index, position, intensity, radius)` as a shadow request at an additional-light index. Repack indexed writes in declared index order through the same logic before upload. Rewriting one entry cannot consume extra slots.

Creation order keeps slots stable when cameras move or brightness changes. Per-view ranking would force the editor's two views to negotiate assignments.

### 2. Append to the shared scene layout and own one fixed depth array

Keep the old counts, `noncasting_lights` field name and `light_source.w` type marker for shader compatibility. Append the following std140 fields to the 864-byte prefix in C++ and `scene.glsl`.

| Offset in bytes | Field | Contents |
| ---: | --- | --- |
| 864 | `vec4 point_params[16]` | Range, inverse range squared, near plane, slot plus one. Zero w means unshadowed. Zero the entire entry for directionals. |
| 1120 | `mat4 point_vp[24]` | The same world-to-clip matrix used for writing and sampling each layer. |
| 2656 | `vec4 point_uv_scale_bias` | Backend `ShadowUvScaleBias()` initialized even without a directional light. |

Assert the offsets and total size of 2672 bytes. Derive layer counts from four slots and six faces. Check the constants, resolution and guard width against shader definitions.

Allocate one single-sample, single-mip, non-cube 512 × 512 × 24 D32SFLOAT array when scene data is created. Expose a borrowed texture to the graph and a frame-local, read-only view of active slots for recording. Both RHIs already support single-layer 2D attachments and sampling a 2D array. A cube array would need extra face-view handling. An atlas would add packing and filtering constraints without saving space at the chosen fixed resolution.

Retain scene set 0 bindings 0 through 3. Add one depth-array comparison binding at 4. Vulkan uses a combined sampler and WebGPU uses texture 4 and sampler 5 under the existing split rule. This avoids runtime descriptor array indexing.

### 3. Use six conventional perspective views and matched comparison depths

Build `BuildPointShadowViews(position, range)` in `Render/Shadow` independently of the camera. Order faces +X, -X, +Y, -Y, +Z, -Z with +Z up on the first four and +Y up on the last two. Use a right-handed projection with zero-to-one depth, aspect 1, the engine's backend Y convention, `near = min(0.05, 0.005 * range)` and `far = range`. Compute `layer = 6 * slot + face`. A two-texel guard on each side widens the field of view to `2 * atan(512 / 508)`. Render the full layer so edge filtering sees adjacent geometry.

Use fixed-function perspective depth. Storing radial distance would require a separate depth-writing path. In `shadow.glsl`, start with the light-to-receiver vector and its largest absolute component m. Return full visibility for a missing slot or m at or inside the near plane. Offset the receiver along its geometric normal by one projected texel, initially `2 * m / 508` world units. Recompute the dominant signed axis after bias, breaking ties X then Y then Z. Apply the selected VP and backend UV transform. Reject invalid w, UV or depth outside the open depth interval as fully lit. Compare `clip.z / clip.w` with a linear `Less` comparison sampler for a single hardware-filtered lookup. Euclidean distance drives attenuation only.

### 4. Record one point pass and reuse one renderer list

Extend the Framework helper beside `ShadowCascadeResources` with `AddSceneShadowPasses`. Make the C++ editor graph and both builtin scripts schedule it once after importing model matrices. Bind it in `RenderGraphFacade` and `RenderPipeline.d.luau`. Track imported images and scheduled producers separately per graph. Reuse an existing import, reject duplicate producer scheduling and keep `ImportShadowCascade` and `AddShadowCascadePasses` directional-only.

```text
GPU model matrices
  ├─ directional cascades ──┐
  ├─ Point Shadow ─────────┴─ shadow reads in Main Lit / Deferred Lighting / editor Lit views
  └─ visible geometry ─────── Forward Main Lit or Deferred GBuffer → Deferred Lighting
```

The point pass declares a depth attachment write and a `ShaderRandomRead` of the render-owned matrices imported after `ShaderRandomWrite`. As with cascades, manage rendering scopes explicitly. Read the current slots at record time. No active slots means no renderer collection or layer work. Otherwise, when draws are enabled, call `RendererManager::FilterAndSortRenderers` once with the existing shadow flag, layer and readiness criteria. Reuse that list unchanged for every active slot and face. Do not query camera visibility, mesh bounds or CPU world matrices for admission.

Each face uses one `BeginRendering` / `EndRendering` pair, subresource `{layer, 1, 0, 1}`, clear depth 1, store, and a full-size viewport and scissor. Clear even when there are no casters. Keep 24 potential faces internal to one graph pass to avoid 24 separate pass declarations or graph rebuilds on light changes.

Add `PointShadowmap` to the builtin PBR and Blinn-Phong libraries, sharing the extended `ShadowMapTemplate.asset`. In `shadowmap.vert.0.glsl`, branch before indexing. The shadow-only `pc.camera_id` selects directional matrices 0–3 or point matrices 4–27 with the directional capacity subtracted. Never use it to index cameras during shadow draws. Use `get_model_matrix()` for both branches, preserving GPU body and child offset composition. Skip custom materials without the new tag. Reusing their old tag could index beyond their four directional matrices.

### 5. Bind only shadow families declared by the current pass

Return directional handles followed by the point handle to new graph callers. With producers disabled the combined operation returns no sampled handles. Main Lit, Deferred Lighting and both editor Lit passes declare each returned image as sampled. GBuffer keeps its existing attachments, depth/stencil behavior and model-matrix read.

Resolve two availability bits from the graph's producers and each pass's sampled handles in `PassRuntime::declaration.image_access`. Carry those bits to `CommandBuffer` mesh draws and the fullscreen scene binding. Supply equivalent information in the editor. A global flag could leak from a failed graph installation or from a different pass.

Prepare all needed scene set variants per frame in flight for Vulkan and WebGPU, including initial bindings and the current model buffer after growth. Use the existing four-layer directional fallback and a small 24-layer point depth array cleared to 1. Even a pass with a packed slot of 3 can then safely address layer 23. Select a prepared variant during recording without mutating earlier draws' descriptors or UBO data.

| Case | Producer work | Lighting result |
| --- | --- | --- |
| Active points | Clear and draw all six faces per slot each frame | Declared consumers sample the current array |
| Zero active slots | None for points | No point occlusion |
| Skip ShadowDraws | Clear active surfaces only | Full direct visibility |
| Skip ShadowPasses | Omit both producers | Both families use fallbacks |
| Legacy graph or undeclared family | Other scheduled work proceeds | Missing family uses its fallback |
| Inside either shadow producer | `ShadowPassScope` forces both fallback bindings | No attachment is bound for sampling |

### 6. Evaluate both lighting models through one helper

Use `sampleAdditionalLight` from `pbr_lighting.glsl` and `blinn_lighting.glsl`. Keep additional directional math intact. For a point, handle the squared-distance guards before normalization or texture access. Evaluate the specified curve using `q = d² / R²` and `w = max(0, 1 - q*q)`. Return a receiver-to-light world unit vector and `color * intensity * w*w / max(d², 0.01) * visibility`. Apply this only to the current direct terms.

PBR rotates the direction to view space. Blinn-Phong reverses it for the incident convention and rotates with `mat3(view)`, removing the current translation from a direction transformed with w = 1. Forward supplies interpolated world position and geometric normal. Deferred uses its existing position reconstruction and stored geometric normal. Keeping the helper upstream of the two lighting models avoids four divergent point implementations.

## Risks / Trade-offs

- **Repeated geometry** → With M eligible single-draw casters and L assigned points the baseline is `6 × L × M` shadow draws. Record face counts and draw counts at 0, 1 and 4 lights. Preserve this baseline for future culling work.
- **Fixed memory** → Budget 24 MiB of depth texels even when idle, approximately 88 MiB together with the existing four 2048² directional layers before alignment and fallbacks. No allocation churn on light changes.
- **Clipping, acne and seams** → Very close blockers can intersect the near plane. Check thin contact gaps, grazing receivers, all axes, edges and corners on each backend. Tune bias and guard values against those captures.
- **False parity** → Two equally incorrect images can agree. Require independent attenuation and occlusion probes in addition to the existing 99% surface-pixel agreement within 6/255 per RGB channel.

A point exactly on a receiver edge can amplify depth reconstruction and normal quantization errors in Deferred. Keep that placement as a diagnostic outside the ordinary image parity threshold. Preserve the existing G-Buffer and attenuation curve. Range validation occurs at runtime. AnnoRefl retains its existing behavior for non-finite values saved to disk.

## Migration Plan

1. Land the serialized range, common light packing and attenuation with shadow sampling disabled until the producer and bindings are ready. Load legacy content with range 10 and leave intensity and shadow requests intact.
2. Ship scene layout, descriptor variants, shader bakes, graph producers and consumers as a compatible unit. Rebuild SPIR-V and WGSL. Document intensity retuning, previously ignored flags, the custom material tag and optional graph upgrade. Old scripts retain directional-only shadows.
3. Verify both pipelines and editor views with mixed lighting, GPU-driven casters and diagnostics. For a point-shadow-only rollback use the directional-only graph operation with point fallbacks. A full rollback restores matching engine, assets and shader binaries together. Retain pre-migration scene copies for authored range values.
