# Render pipelines as scripts

A level can own its frame graph. Instead of the hardcoded
`ComplexRenderGraphBuilder` choosing the passes, a script asset declares the
textures, buffers, passes and per-pass commands, and the compiled graph is
installed through the same seam the C++ builder used.

The graph compiler keeps every hard part: topological ordering, barrier
synthesis, transient materialization and lifetime, and the present texture's
final access. A script never authors synchronization.

## Where it lives

| Piece | File |
| --- | --- |
| Builder and command facade | `engine/Script/Render/RenderGraphFacade.{h,cpp}` |
| Pipeline-script kind | `RenderPipelineScript::BuildFromAsset` (same files) |
| Shipped default pipeline | `builtin_assets/pipeline/default_pipeline.luau` |
| Facade declarations | `engine/Script/luau/RenderPipeline.d.luau` |
| Level opt-in | `LevelAsset::m_pipeline_script` |

## What a pipeline script looks like

```lua
--!strict
local Pipeline = {}

function Pipeline:BuildGraph(rg: RenderGraphBuilder)
    local hdr = rg:CreateTexture{
        width = 1, height = 1, format = "R11G11B10UFloat", resizable = true, name = "HDR Color",
    }
    local final = rg:CreateTexture{
        width = 1, height = 1, format = "R8G8B8A8UNorm", resizable = true, name = "Final Color",
    }

    rg:AddPass{
        name = "Main Lit pass",
        color_attachments = {
            { handle = hdr, load = "clear", store = "store", clear = self.background },
        },
        render_pass = true,
        execute = function(cmd: RenderCommandTable)
            cmd:SetViewport()
            if not cmd:UseActiveCamera() then
                return
            end
            cmd:DrawRenderers("Lit")
            cmd:Skybox()
        end,
    }

    rg:Build(final)
end

return Pipeline
```

`rg:Build(present)` names the texture the frame is presented from. It does not
install anything: the engine compiles the graph after the script returns and
installs it only if that succeeds.

## The facade surface

Builder:

- `CreateTexture(desc)` — a transient texture; `resizable = true` makes the RTT
  manager keep it at the current window size, so a resize needs no rebuild.
- `CreateBuffer(usage, size, name)` — a transient buffer.
- `ImportModelMatrices()` — the render-owned model matrices buffer.
- `ImportShadowCascade(slot)` / `AddShadowCascadePasses(add_passes, add_draws)` —
  the shadow map storage and the engine's cascade passes.
- `AddPass(spec)` — name, affinity, image/buffer accesses, color and depth
  attachments, an optional `execute` callback, and `render_pass` to wrap the
  callback in a render pass.
- `Build(present)` — declare the present texture.

Command table, handed to each pass callback once per frame:

- `SetViewport()`, `UseActiveCamera()` (returns whether the scene has one).
- `DrawRenderers(tag)`, `DrawMesh(tag, index)`.
- `Skybox()`, `GUIDraw()`, `BlitColor(source, destination)`.
- `Dispatch(shader_asset, resources, x, y, z)` — the kernel is keyed by the
  shader asset; `resources` maps interface names to `{ image = handle }` or
  `{ buffer = handle }`.
- `TextureExtent(handle)` — the resolved size, for dispatch group counts.

Deliberately absent: barrier placement, descriptor-set manipulation, frame
lifecycle (acquire/submit/present), and present-access authoring. They are not
bound at all, which is why they cannot be typed against — see
`RenderPipeline.d.luau`.

## Error containment and atomicity

- A script that throws during `BuildGraph` produces no graph. The previously
  installed graph keeps rendering, and `MainClass` logs the failure at critical
  level.
- A pass callback that throws while recording is reported and that pass is
  disabled from then on. The frame submits what was recorded; the other passes
  and the frame loop continue.

## Enabling it for a level

Set `LevelAsset::pipeline_script` to a `ScriptAsset` whose class defines
`BuildGraph`. On load, the level installs that graph; hosts that build a default
graph (the physics app) check `MainClass::HasRenderGraph()` first, so a level
with a pipeline script keeps it and a level without one gets the fallback.

## Migration and deprecation

The pilot proved the port with an automated structural-equivalence test
(`test/engine/headless/script_pipeline_pilot_test`): the script-built graph and
the C++ builder's graph are compiled and compared pass by pass — names and
declared access roles — and the shipped pipeline runs headless for several
frames. A CI test also runs the engine's `luau-analyze` over the shipped
pipeline scripts against the engine and facade declarations
(`luau_analyze_pipeline_scripts`).

`ComplexRenderGraphBuilder` is therefore on its way out, with its removal and
the editor-graph migration deferred to a follow-up change until the pilot has
held in real use. Until then it stays the fallback and must be kept working.

Manual acceptance that a hosted run still needs: a windowed A/B of the script
pipeline against the C++ default (visual comparison), and a Vulkan validation
run across a window resize. The headless suite covers frame recording with
validation enabled, but neither a window resize nor a human comparison.
