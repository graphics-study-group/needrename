# Design

## Context

`RenderGraphFacade::CommandDispatch` resolves names to current graph resources during recording. `CommandBuffer::DrawRenderers` instead visits renderers, resolves material instances and looks up a template by tag and runtime formats. `MaterialLibrary` already handles shader modules, reflection and pipeline variants. Its set 2 assumptions serve object materials. Several facade commands still use the presentation extent for every target.

`MainClass::InstallPipelineScript` builds a candidate with `ScriptSystem::Pipeline()` and publishes a graph and present handle on success. Today `LevelAsset::LoadToWorld` may call it while loading a level. PhysicsApp borrows the result at commit. These ownership rules currently appear in three separate specs.

## Goals / Non-Goals

Enable asset authors to record an offscreen graphics effect independently of scene geometry, then reuse that mechanism with view data. Keep the existing whole-graph install and callback lifetimes. Leave startup file formats, live pipeline switching, multi-view scheduling, editor migration and user-authored descriptor layouts for other work.

## Decisions

### Give graphics the same input convention as compute

Add `DrawFullscreen(templateAsset, resources)` to graphics callbacks. Use the same named entries containing `image` or `buffer` handles as `Dispatch`. Select the template directly by asset path. Its vertex shader generates one fullscreen triangle from the vertex index with no mesh inputs. Its fragment shader writes to the active color attachments. Multiple draws share a rendering scope and its initial load or clear.

| Moment | Input | Responsibility |
| --- | --- | --- |
| Build | `images`, `buffers`, attachments and actions | Declare all graph uses, including sampled shadow imports. Compile edges and transitions. |
| Record | Template and named handles | Resolve current views or buffers. Check the graphics scope, active pass declarations, resource kind, reflected access and format compatibility. |
| Draw | Template state and reflected bindings | Bind engine data and pass resources, apply dynamic state, and draw into the current attachments. |

A callback can choose a different template on each invocation, so its table cannot establish dependencies during compilation. Inferring uses by executing callbacks early would change their lifetime and side effects. Keep the familiar two steps used by Bloom. The input table describes shader bindings. Graphics outputs already have attachment locations.

### Share graphics construction and isolate per-draw resources

Factor template compilation, shader interface loading, layout handling and pipeline creation out of the tag-specific path. Retain the existing library lookup for object draws. Key fullscreen variants by template identity, shader and state identity, an empty vertex input and the actual rendering signature including color order, depth, stencil and sample count. Avoid a synthetic material library or permanent instance for every graph target.

| Binding | Fullscreen meaning |
| --- | --- |
| Set 0 | Compatible scene layout with lights and shadow maps. SceneDataManager retains ownership. No per-object matrix lookup is needed. |
| Set 1 | Existing camera array and the selected camera index via compatible draw constants. Preserve offsets for backend emulation. |
| Set 2 | Reflect named pass inputs. Allow a layout without a material uniform block. Keep object material binding behavior intact. |
| WebGPU group 3 | Reserve the existing push-constant emulation path. Account for split texture and sampler slots in reflected layouts. |

Resolve handles during the callback using a scoped view of the pass declarations. Share input decoding with compute where possible. Keep GPU binding state valid until completion, including earlier draws in the same pass. Refresh resource identities after resize or graph replacement. Preserve the lifetime of asset references and name storage during resolution. A pipeline cache entry cannot stand in for a live resource binding.

### Use the current rendering area

Pass the rendering extent through the recording context. Use it for viewport and scissor setup, renderer lists, individual meshes, skybox and fullscreen draws. Preserve a deliberately selected viewport within the target. Keep `TextureExtent` for dispatch dimensions. Test with a target smaller than presentation and a nonzero active camera slot. A template that needs no camera may run with no active camera.

### Keep the host in charge of one graph

1. Choose an asset path or GUID in host C++ before initialization. Builtin scripts stay under `builtin_assets/pipeline/` and projects may place scripts under their mounted `res://pipeline/` directory.
2. Once Framework, the Pipeline VM and asset mounts are ready, supply background, diagnostics and GUI settings. Resolve the selected asset and use `InstallPipelineScript`. With no selection and no graph, call `InstallDefaultPipeline`. Explicit selection failure is reported, with no silent fallback.
3. Remove the reflected pipeline field and the install call from level loading. Preserve default camera, skybox and scene restoration. A load has no authority to change an installed graph or install a missing one.
4. PhysicsApp keeps any host-installed graph, otherwise installs its default at commit after model matrix initialization. Borrow the graph and final handle together after successful installation. Keep existing shutdown ordering.

An engine-owned forward/deferred enum would exclude project assets. A startup configuration reader can later supply the same selection without altering level or graph semantics.

## Risks / Trade-offs

- A script typo may surface only during recording → validate what is known at build time, diagnose late errors with the pass, asset and input, and keep the existing partial-frame and callback-disable behavior.
- Failed builds or late graph replacement can invalidate borrowed state → publish only after successful compilation and retain the existing graph retirement and VM lifetime guarantees.
- A legacy field may trigger asset resolution during deserialization → exercise an unresolvable legacy GUID and a load/save round trip, adding a compatibility reader only if required.

## Migration Plan

Inventory level references before resaving assets. Move each desired choice into its host, remove the reflected field, update examples, tests and the script reference together. Preserve original archives for rollback because a rewritten level no longer stores the selection. Validate this stage with a project script using two offscreen draws and two successive levels. No deferred pipeline is needed.

## Integration note

When syncing the changes, remove “per-level pipeline selection” from the purpose of `render-graph-scripting`. The host selects the script before the first frame. No checked-in level contained a serialized pipeline choice at migration time. PhysicsApp retains its existing default fallback after checking the installed graph.
