# Materials and render pipelines

**Status** · The builtin forward pipeline runs today. The host ownership changes, general fullscreen draws and deferred pipeline described below are proposals. Use the [pipeline script reference](../docs/render_pipeline_scripts.md) for the current API.

A **frame pipeline** decides which passes run and what each pass reads and writes. A **material template** describes shaders and graphics state for a draw. A pass can issue many draws, and several draws can share a template. This distinction explains how the same material assets can serve both forward and deferred rendering.

[Current materials](#1-follow-a-material-today) · [Frame ownership](#2-who-builds-and-owns-the-frame) · [Graph and bindings](#3-declaring-a-use-and-binding-an-input) · [Deferred example](#4-one-scene-two-lighting-draws) · [Shaders](#5-shader-contracts) · [Extensions](#6-extending-the-pipeline) · [Rollout](#7-rollout-and-verification)

## 1. Follow a material today

Open [Solid Color Red](../builtin_assets/materials/solid_color_red.asset) and [Solid Color Blue](../builtin_assets/materials/solid_color_blue.asset). Their `albedoFactor` values differ. Both reference the same [PBR library](../builtin_assets/material_libraries/PBRLibrary.asset). [Dark Grey Blinn-Phong](../builtin_assets/materials/solid_color_dark_grey_blinn_phong.asset) uses a [different library](../builtin_assets/material_libraries/BlinnPhongLibrary.asset) with parameters for ambient and specular response.

| Concept | Question it answers | Where to look |
| --- | --- | --- |
| Material asset | Which library and named values or textures does this surface use? | [MaterialAsset](../engine/Render/Asset/Material/MaterialAsset.h) |
| Material instance | How are these values bound for the selected template and frame? | [MaterialInstance](../engine/Render/Pipeline/Material/MaterialInstance.cpp) |
| Material library | Which template serves a draw tag such as `Lit` or `Shadowmap`? | [MaterialLibraryAsset](../engine/Render/Asset/Material/MaterialLibraryAsset.h) |
| Material template | Which shader stages, rasterization, depth, stencil and blend settings describe a draw? | [PBRTemplate](../builtin_assets/material_templates/PBRTemplate.asset) |
| Runtime graphics pipeline | Which compiled variant fits this mesh and the current attachments? | [MaterialLibrary](../engine/Render/Pipeline/Material/MaterialLibrary.cpp) and [MaterialTemplate](../engine/Render/Pipeline/Material/MaterialTemplate.cpp) |

The [default pipeline](../builtin_assets/pipeline/default_pipeline.luau) calls `DrawRenderers("Lit")` inside its main graphics pass. [CommandBuffer](../engine/Render/Pipeline/CommandBuffer.cpp) walks the renderer list. For each renderer it resolves the material instance, asks its library for the tag with the current mesh and attachment formats, binds the instance and draws. If a library lacks the tag, lookup reports it and that draw is skipped.

| Object | `Lit` today | `Shadowmap` today | Proposed `GBuffer` |
| --- | --- | --- | --- |
| Red PBR | PBR template | Shared shadow template | PBR writer |
| Blue PBR | PBR template | Shared shadow template | PBR writer |
| Dark grey Blinn-Phong | Blinn-Phong template | Shared shadow template | Blinn-Phong writer |

A tag is a lookup key. The Luau pass name is a graph label. The script decides when to request a tag. Adding a template to a library alone never schedules a pass.

## 2. Who builds and owns the frame?

### Current implementation

[MainClass](../engine/Framework/MainClass.cpp) asks the [Pipeline VM](script_system.md#9-pipeline) to build a candidate graph. The script declares resources and callbacks, then picks the final texture with `Build`. The engine compiles the graph and installs it together with the present handle on success. A failed build leaves the old pair intact. An error during recording follows a different path. The recorded work remains and the failing callback is disabled for later frames.

[LevelAsset](../engine/Framework/Scene/LevelAsset.cpp) can currently request pipeline installation while restoring a scene. Hosts commonly check `HasRenderGraph` before requesting the forward default.

### Proposed ownership after stage 2

1. The host chooses a path or GUID before initialization. Builtin scripts live under `builtin://pipeline/`. A project can keep its own ScriptAsset and Luau sidecar under its [mounted asset directory](asset_database.md#assetpath), for example `res://pipeline/studio.asset`.
2. Once Framework, the script service and asset mounts are ready, the host supplies background, diagnostic flags and GUI options. It installs the selected script explicitly. An unconfigured host with no graph installs the forward default.
3. A level restores its scene, camera and skybox. It leaves the graph and present handle alone. Before resaving a legacy level, move any intended pipeline choice into the host. The proposed loader ignores the old field and future saves omit it.
4. MainClass owns the installed graph. PhysicsApp borrows the graph and final handle after installation. Shutdown retires callbacks while their VM is alive.

A C++ host choice is sufficient for this stage. A future startup file can provide the same path or GUID. Live switching, scheduling multiple views and editor adoption remain separate work.

## 3. Declaring a use and binding an input

The existing Bloom pass illustrates both operations. Look at its [Luau declaration and callback](../builtin_assets/pipeline/default_pipeline.luau) alongside the [compute shader](../builtin_assets/shaders/bloom.comp.0.glsl).

| Question | Bloom today | Proposed fullscreen lighting |
| --- | --- | --- |
| What must the graph know during build? | HDR is sampled and final color is written as storage. | G-Buffer colors, depth and shadows are read. Depth/stencil is attached read-only. HDR is the color attachment. |
| What does the callback bind? | `Dispatch` maps `inputImage` and `outputImage` to current graph resources. | `DrawFullscreen` selects a template and maps its named inputs to current graph resources. |
| Where does output go? | The shader writes the named storage image. | Fragment output locations map to the current color attachments. |

The graph needs access declarations before any frame callback runs. The shader needs concrete views or buffers when the draw is recorded. The proposed graphics command uses the same named handle convention as compute. It checks the names against reflection and the handles against the pass declarations. Re-resolving a handle after resize picks up the new view. [RenderGraphFacade](../engine/Framework/Script/Render/RenderGraphFacade.cpp) is the boundary between script commands and the renderer.

### Proposed ordering after stage 1

Suppose geometry writes depth, lighting reads it, a debug view samples it, and a later pass clears it. Both readers need the geometry result. The clear waits for both. A read after the clear sees the new value.

```mermaid
flowchart LR
    G["Geometry writes v1"] --> L["Lighting reads v1"]
    G --> V["Debug view reads v1"]
    L --> C["Clear writes v2"]
    V --> C
    C --> R["Later read sees v2"]
```

The versions are implicit. Declaration order identifies the value. The graph can schedule independent readers freely, then derive synchronization from the actual order. A first read of an uninitialized transient or a load after discard is an error. A clear defines fresh contents even when later fragments test depth. An imported resource can supply an initial value.

The current [graph compiler](../engine/Render/Pipeline/RenderGraph/RenderGraphBuilder.cpp) can reverse transient read/write pairs. Stage 1 removes that behavior and preserves simultaneous sampled and read-only attachment uses of a texture. This is what allows lighting to test stencil and fetch raw depth from the same storage.

## 4. One scene, two lighting draws

**Proposed stage 3** · The forward default remains `builtin://pipeline/default_pipeline.asset`. The optional deferred entry will be `builtin://pipeline/deferred_pipeline.asset`. The diagram compares two separate starts with the same three objects. Each start follows one route.

```mermaid
flowchart TD
    S["Scene, camera and render-owned transforms"] --> H["Shadow cascades"]
    S --> F["Forward · Lit object draws"]
    H --> F
    S --> G["Deferred · GBuffer object draws"]
    G --> B["Surface data, depth and model stencil"]
    subgraph L["One deferred lighting pass"]
        P["Fullscreen PBR · stencil 1"] --> Q["Fullscreen Blinn-Phong · stencil 2"]
    end
    B --> L
    H --> L
    F --> O["Background, post-processing and optional GUI"]
    L --> O
    O --> T["Final color"]
```

In forward rendering each `Lit` draw samples its material and computes light response immediately. In deferred rendering the geometry draws store the inputs that the lighting shaders will need. The red and blue objects write different albedos and the same model reference. The grey object writes its Blinn-Phong inputs and a different reference.

The deferred script explicitly issues **two fullscreen draws in one lighting pass**. It selects the lighting templates directly. The PBR draw handles both PBR surfaces. The Blinn-Phong draw handles the grey surface. Neither needs a mesh, an instance per pixel or a second traversal of the renderer list. A scene with hundreds of PBR instances still uses one PBR lighting draw. This initial script also issues a configured draw when its model happens to be absent.

### Which model owns a pixel?

The proposed builtin pipeline uses the low four stencil bits. These numbers are an agreement among its assets.

| Value under mask `0x0F` | Meaning |
| --- | --- |
| 0 | Uncovered background |
| 1 | PBR |
| 2 | Blinn-Phong |
| 3–15 | Available to compatible project models |

Geometry clears stencil to zero. A writer uses Always and replaces only the masked bits on a successful depth and stencil test. Both failure operations keep the old value. If grey geometry is behind a red object, the visible pixel ends up with reference 1 in either submission order. Masked draws preserve any high bits set after the initial clear. For example, a PBR fragment that passes over a stored value of `0xA2` changes it to `0xA1`. The PBR lighting draw sees 1 after applying its read mask.

Lighting binds both aspects read-only. Each template compares for equality with its own reference, uses a zero write mask and disables depth writes. The shader fetches raw depth at the current pixel to reconstruct position. The skybox fills only uncovered pixels. With no active camera the host background still defines the frame.

## 5. Shader contracts

The existing [interface.glsl](../builtin_assets/shaders/include/engine/interface.glsl) describes shared scene and camera data and object transforms. The proposed split keeps that include valid for old shaders. Smaller guarded includes let fullscreen shaders request view and screen data without performing an object transform.

| Binding | Object draw | Proposed fullscreen draw |
| --- | --- | --- |
| Set 0 | Scene lights, shadow maps and model matrices | Same compatible scene layout, lighting reads lights and shadows |
| Set 1 | Camera array | Same array and selected camera index |
| Set 2 | Instance parameters and textures | Named pass resources such as G-Buffer images and raw depth |
| Draw constants | Model transform, camera ID and optional matrix index | Compatible camera selection with the same offsets |

Set 0 binding 1 is the shadow array. Binding 2 is reserved for backends that split its sampler. Model matrices are at binding 3. [SceneDataManager](../engine/Render/RenderSystem/SceneDataManager.cpp) already owns the scene data, cascade resources and matrix buffer. [CameraManager](../engine/Render/RenderSystem/CameraManager.h) supplies view data. The planned split keeps these responsibilities in place.

A G-Buffer writer and its lighting shader must agree on what every channel means. The initial candidate uses four color targets plus combined depth/stencil. PBR needs both the perturbed shading normal and the geometric normal used by [cascade shadow bias](../builtin_assets/shaders/include/engine/shadow.glsl). Blinn-Phong needs specular color, fractional shininess and the ambient contribution. Channel packing and tolerances remain subject to image tests. See the [deferred design](../openspec/changes/add-deferred-render-pipeline/design.md) for the candidate layout.

## 6. Extending the pipeline

| Desired change | Authoring work after stage 3 |
| --- | --- |
| Change a PBR color or texture | Edit a material asset. Reuse its library and both lighting paths. |
| Evaluate a surface differently but retain PBR lighting | Add a compatible G-Buffer writer and a library mapping. Supply a matching `Lit` template for forward use. |
| Add a new lighting model | Choose an unused reference, define the surface encoding, pair a writer with a fullscreen lighting template and add its draw to a project script. |
| Add a post effect | Declare inputs and output in the graph, then bind the named inputs in a fullscreen draw or dispatch. |
| Change frame composition | Supply a project pipeline script and select its asset in the host. |

For example, a project can use reference 3 for a stylized opaque model. Its writer stores the inputs in the shared targets and its lighting draw tests for 3. The two builtin lighting shaders stay unchanged. If the model needs more storage, the project must coordinate its attachment layout and all participating templates. A missing `GBuffer` tag has no automatic forward fallback.

## 7. Rollout and verification

| Stage | Proposal | Evidence needed before marking it implemented |
| --- | --- | --- |
| 1 · Proposed | [Graph ordering and depth/stencil](../openspec/changes/support-render-graph-depth-stencil/proposal.md) | Actual recording order, rejection of invalid reads and pixel readback for stencil and raw depth on both backends |
| 2 · Proposed | [Fullscreen draws and host selection](../openspec/changes/add-scripted-fullscreen-passes/proposal.md) | Two offscreen draws, resize, invalid bindings, legacy levels and unchanged graph identity across level loads |
| 3 · Proposed | [Deferred pipeline](../openspec/changes/add-deferred-render-pipeline/proposal.md) | Forward comparisons, overlap in both orders, shadows, physics motion, GUI, resize and a project-defined third model |

Update each row and its corresponding section as the change lands. Replace proposal links with stable specification links on archive. The initial deferred scope covers opaque surfaces. Transparency, particles and special forward passes remain future work.
