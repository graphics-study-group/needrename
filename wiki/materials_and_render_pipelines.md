# Materials and render pipelines

**Status** · Forward is the default. The [opaque deferred pipeline](../builtin_assets/pipeline/deferred_pipeline.luau) is an explicit host choice. Both use the [same script API](../docs/render_pipeline_scripts.md) and builtin material instances.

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

| Object | `Lit` today | `Shadowmap` today | `GBuffer` |
| --- | --- | --- | --- |
| Red PBR | PBR template | Shared shadow template | PBR writer |
| Blue PBR | PBR template | Shared shadow template | PBR writer |
| Dark grey Blinn-Phong | Blinn-Phong template | Shared shadow template | Blinn-Phong writer |

A tag is a lookup key. The Luau pass name is a graph label. The script decides when to request a tag. Adding a template to a library alone never schedules a pass.

## 2. Who builds and owns the frame?

### Current implementation

[MainClass](../engine/Framework/MainClass.cpp) asks the [Pipeline VM](script_system.md#9-pipeline) to build a candidate graph. The script declares resources and callbacks, then picks the final texture with `Build`. The engine compiles the graph and installs it together with the present handle on success. A failed build leaves the old pair intact. An error during recording follows a different path. The recorded work remains and the failing callback is disabled for later frames.

### Selecting a pipeline

1. The host chooses a path or GUID before initialization. Builtin scripts live under `builtin://pipeline/`. A project can keep its own ScriptAsset and Luau sidecar under its [mounted asset directory](asset_database.md#assetpath), for example `res://pipeline/studio.asset`.
2. Once Framework, the script service and asset mounts are ready, the host supplies background, diagnostic flags and GUI options. It installs the selected script explicitly. An unconfigured host with no graph installs the forward default.
3. A level restores its scene, camera and skybox. It leaves the graph and present handle alone. Before resaving a legacy level, move any intended pipeline choice into the host. The loader ignores the old field and future saves omit it.
4. MainClass owns the installed graph. PhysicsApp borrows the graph and final handle after installation. Shutdown retires callbacks while their VM is alive.

In PhysicsApp, install the selected script after `Create` and before `CommitScene`. Commit keeps an installed graph. See the [offscreen host test](../test/app/physics/physics_app_offscreen_test.cpp). A future startup file can provide the same path or GUID. Live switching, scheduling multiple views and editor adoption remain separate work.

## 3. Declaring a use and binding an input

The existing Bloom pass illustrates both operations. Look at its [Luau declaration and callback](../builtin_assets/pipeline/default_pipeline.luau) alongside the [compute shader](../builtin_assets/shaders/bloom.comp.0.glsl).

| Question | Bloom today | Fullscreen lighting |
| --- | --- | --- |
| What must the graph know during build? | HDR is sampled and final color is written as storage. | G-Buffer colors, depth and shadows are read. Depth/stencil is attached read-only. HDR is the color attachment. |
| What does the callback bind? | `Dispatch` maps `inputImage` and `outputImage` to current graph resources. | `DrawFullscreen` selects a template and maps its named inputs to current graph resources. |
| Where does output go? | The shader writes the named storage image. | Fragment output locations map to the current color attachments. |

The graph needs access declarations before any frame callback runs. The shader needs concrete views or buffers when the draw is recorded. The graphics command uses the same named handle convention as compute. It checks the names against reflection and the handles against the pass declarations. Re-resolving a handle after resize picks up the new view. [RenderGraphFacade](../engine/Framework/Script/Render/RenderGraphFacade.cpp) is the boundary between script commands and the renderer.

### Declaration order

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

The [graph compiler](../engine/Render/Pipeline/RenderGraph/RenderGraphBuilder.cpp) tracks the last writer and outstanding readers for each resource. It combines sampled access and read-only attachment access within a single pass. Lighting can therefore test stencil and fetch raw depth from the same storage. Both depth and stencil must be read-only in this case.

## 4. One scene, two lighting draws

The forward default remains `builtin://pipeline/default_pipeline.asset`. The optional deferred entry is `builtin://pipeline/deferred_pipeline.asset`. The diagram compares two separate starts with the same three objects. Each start follows one route.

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

The builtin pipeline uses the low four stencil bits. These numbers are an agreement among its assets.

| Value under mask `0x0F` | Meaning |
| --- | --- |
| 0 | Uncovered background |
| 1 | PBR |
| 2 | Blinn-Phong |
| 3–15 | Available to compatible project models |

Geometry clears stencil to zero. A writer uses Always and replaces only the masked bits on a successful depth and stencil test. Both failure operations keep the old value. If grey geometry is behind a red object, the visible pixel ends up with reference 1 in either submission order. Masked draws preserve any high bits set after the initial clear. For example, a PBR fragment that passes over a stored value of `0xA2` changes it to `0xA1`. The PBR lighting draw sees 1 after applying its read mask.

Lighting binds both aspects read-only. Each template compares for equality with its own reference, uses a zero write mask and disables depth writes. The shader fetches raw depth at the current pixel to reconstruct position. The skybox fills only uncovered pixels. With no active camera the host background still defines the frame.

## 5. Shader contracts

The existing [interface.glsl](../builtin_assets/shaders/include/engine/interface.glsl) describes shared scene and camera data and object transforms. The split keeps that include valid for old shaders. Smaller guarded includes let fullscreen shaders request view and screen data without performing an object transform.

| Binding | Object draw | Fullscreen draw |
| --- | --- | --- |
| Set 0 | Scene lights, shadow maps and model matrices | Same compatible scene layout, lighting reads lights and shadows |
| Set 1 | Camera array | Same array and selected camera index |
| Set 2 | Instance parameters and textures | Named pass resources such as G-Buffer images and raw depth |
| Draw constants | Model transform, camera ID and optional matrix index | Compatible camera selection with the same offsets |

Set 0 binding 1 is the shadow array. Binding 2 is reserved for backends that split its sampler. Model matrices are at binding 3. [SceneDataManager](../engine/Render/RenderSystem/SceneDataManager.cpp) already owns the scene data, cascade resources and matrix buffer. [CameraManager](../engine/Render/RenderSystem/CameraManager.h) supplies view data. The split keeps these responsibilities in place.

### Builtin pixel layout

The four single-sample targets occupy 16 bytes per pixel before depth/stencil. They are renderable and sampleable on the tested desktop devices. The [PBR writer](../builtin_assets/shaders/pbr_gbuffer.frag.0.glsl) and [Blinn-Phong writer](../builtin_assets/shaders/blinn_gbuffer.frag.0.glsl) share locations. Stencil determines which decoder reads a pixel.

| Location and input | Format | PBR | Blinn-Phong |
| --- | --- | --- | --- |
| 0 · `gBase` | RGBA8 UNorm | Linear albedo RGB, metalness A | Base RGB, A = 1 |
| 1 · `gSurface` | RGBA8 UNorm | Shading normal high bytes RG, roughness B, A = 0 | Specular RGB, A = 0 |
| 2 · `gGeometry` | RGBA8 UNorm | Geometric normal RG, shading normal low bytes BA | Geometric normal RG, half-float exponent in BA, low byte first |
| 3 · `gRadiance` | R11G11B10 unsigned float | Emissive RGB | Ambient multiplied by base RGB |
| `sceneDepth` | Depth24PlusStencil8 request | Device depth and reference 1 | Device depth and reference 2 |

The [codec](../builtin_assets/shaders/include/engine/gbuffer.glsl) maps unit world normals to two octahedral coordinates. The PBR shader reconstructs each 16-bit coordinate from normalized channels as `(256 * high + low) / 257`. Keeping only eight bits caused visible highlight drift. The separate geometric normal drives [cascade bias](../builtin_assets/shaders/include/engine/shadow.glsl). UNorm channels clamp to [0, 1]. Keep emissive and ambient contributions nonnegative and shininess within finite half range. [Screen reconstruction](../builtin_assets/shaders/include/engine/screen.glsl) assumes the engine's centered perspective projection, rigid view, pixel centers and [0, 1] depth. Orthographic and asymmetric projection matrices require a different reconstruction.

A CPU round trip over 65,536 Fibonacci sphere directions measured maximum angular errors of 0.928° for the geometric normal and 0.00365° for the PBR shading normal (rounded up). These figures describe the sampled directions. The builtin grey material's exponent 96.078453 becomes 96.0625. The 8-bit factor quantization step is 1/255. The red material's metalness 0.5 rounds to 128/255 and roughness 0.2 to 51/255. A CPU nearest-value check of the 6/6/5 mantissa bits of R11G11B10 maps (4.1, 2.2, 1.3) to (4.125, 2.1875, 1.3125). The final RGBA8 target clips values above 1, so this check uses the format directly. This codec does not preserve arbitrary HDR albedo or specular colors.

The [lighting inputs](../builtin_assets/shaders/include/engine/deferred_inputs.glsl) use set 2 bindings 0–4 in table order. Read raw depth through a depth-only view. The attachment retains both aspects. Lighting templates use a vertex-index triangle. [PBR](../builtin_assets/material_templates/PBRLightingTemplate.asset) and [Blinn-Phong](../builtin_assets/material_templates/BlinnPhongLightingTemplate.asset) have independent fragment shaders. The same lighting functions are also called from the forward shaders.

## 6. Extending the pipeline

| Desired change | Authoring work |
| --- | --- |
| Change a PBR color or texture | Edit a material asset. Reuse its library and both lighting paths. |
| Evaluate a surface differently but retain PBR lighting | Add a compatible G-Buffer writer and a library mapping. Supply a matching `Lit` template for forward use. |
| Add a new lighting model | Choose an unused reference, define the surface encoding, pair a writer with a fullscreen lighting template and add its draw to a project script. |
| Add a post effect | Declare inputs and output in the graph, then bind the named inputs in a fullscreen draw or dispatch. |
| Change frame composition | Supply a project pipeline script and select its asset in the host. |

For example, a project can use reference 3 for a stylized opaque model. Its writer stores the inputs in the shared targets and its lighting draw tests for 3. The two builtin lighting shaders stay unchanged. If the model needs more storage, the project must coordinate its attachment layout and all participating templates. A missing `GBuffer` tag has no automatic forward fallback.

### Example project extension

The [project fixture](../test/engine/headless/script_pipeline_test.cpp) mounts a temporary `res://` directory. It clones the staged PBR templates with fresh GUIDs, maps a project library's `GBuffer` tag to the new writer and points a red material at the library. It inserts `cmd:DrawFullscreen("res://reader.asset", inputs)` into the project's copy of the lighting callback. The writer uses reference 3. To catch accidental high-bit writes, this diagnostic graph clears stencil to `0xA0` and checks all eight bits against `0xA3`. A regular extension would compare 3 under mask 15. This example reuses the PBR shader pair. Supply new shader assets to change the actual lighting equation.

## 7. Rollout and verification

| Area | Regression coverage |
| --- | --- |
| Graph | `new_rendergraph_test` checks invalid read order and actual callbacks. `rendergraph_transient_buffer_test` reads back two versions on Vulkan. |
| Bindings | `script_pipeline_test` covers invalid named inputs, expired scopes, level loads, failed replacement, camera slot 2, offscreen copies, stencil routing and attachment recreation. |
| Lighting | Compare two overlapping cubes at 1280 × 720, reversing the nearer model and enabling the shadow caster. Both desktop Debug backends reported zero pixels with an RGB channel error above 6/255 in these three frames. The threshold allows one percent of the visible surface count. This compares against the shared forward shaders. |
| Host | Desktop PhysicsApp runs the default and preinstalled deferred paths in separate processes, including a windowed scene and an offscreen moving body. |

For a baseline comparison, run `script_pipeline_test --capture <existing-directory>` with separate runtime data roots. Each run writes three tightly packed RGBA8 forward images. In a comparison against the original forward fragments at `3dcb9af2`, with the red material's emissive factor set to (0.04, 0.02, 0.01), all three forward captures matched byte for byte on each backend. Maximum deferred differences in the red/grey pixel groups were 4/4, 2/1 and 2/1 byte values respectively. These groups use a red-channel threshold, so saturated highlights can fall into the grey group.

A 128 × 63 [probe](../builtin_assets/shaders/depth_probe.frag.0.glsl) clears both aspects, clears only depth to 0.25 and samples it while testing stencil against 0xA3. All red bytes must be 64. Green checks the imported identity matrix in a named storage buffer. Blue and alpha check reconstructed world X and Z against the CPU inverse view-projection matrix at three off-center pixels, within one byte. The project fixture checks exact image equality after reversing geometry and lighting order, then checks the third class at the center and retains the same graph across a level load. Resaved legacy levels drop the obsolete field even when the original archive was retained.

The mixed scene also runs in a second process with `script_pipeline_test --deferred-first`. For GPU motion, use `physics_app_offscreen_test --forward --capture forward.rgba` and repeat with `--deferred` and a different filename. Each output contains two consecutive 256 × 256 RGBA8 frames of the same yellow floor and green falling sphere with directional shadows. The second frame follows ten physics steps. Fixing the colors is important because PhysicsApp otherwise randomizes them.

| Debug backend | Pixels over 6/255, initial / moving | Maximum channel delta, initial / moving | 99th percentile in both frames |
| --- | --- | --- | --- |
| Vulkan | 29 / 29 | 22 / 22 | 1/255 |
| Desktop WebGPU | 2 / 2 | 8 / 8 | 1/255 |

The motion comparison counts all 65,536 pixels per frame. Vulkan synchronization validation reported no hazards on the final run. Desktop WebGPU's slower PhysicsApp Debug cases were invoked directly because that configuration disables them in CTest. Use `physics_app_windowed_test 12 --deferred` to exercise resize and restore.

The image measurements apply to these fixtures only. The resize check changes the render target reference size to 1280 × 361, ignores a zero extent and restores 1280 × 720. A separate deferred window test resized the actual desktop window to 961 × 541, minimized it, restored it and continued presenting on both backends. Vulkan recorded the GUI overlay. Desktop WebGPU does not exercise browser presentation. Transparency, particles, special forward passes, automatic model discovery and live switching are outside this implementation.
