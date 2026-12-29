# Render pipeline scripts

A pipeline is a `ScriptAsset` that describes one frame. Framework runs its
`BuildGraph` method in the host VM. The render graph compiler orders passes,
manages transient resources and derives synchronization and final texture access.

## Host setup

1. Call `MainClass::Initialize` and `LoadBuiltinAssets`.
2. Set the background colour, diagnostic flags and GUI option before `LoadProject`.
   Loading a level with a valid `LevelAsset::m_pipeline_script` requests installation
   of that script.
3. Check `HasRenderGraph()`. If the host needs a graph, call
   `InstallDefaultPipeline()` for `builtin://pipeline/default_pipeline.asset`
   or pass a compiled graph and its present texture to `SetRenderGraph`.

`MainClass` installs the graph and its present handle together after compilation.
A failed install logs a critical error and preserves the active graph and handle.

## Writing a pipeline

Import a `.luau` module and assign its asset to the level. This example clears
a window-sized colour target and presents it.

```lua
--!strict
local Pipeline = {}

function Pipeline:BuildGraph(rg: RenderGraphBuilder)
    local output = rg:CreateTexture{
        width = 1, height = 1, format = "R8G8B8A8UNorm", resizable = true,
    }
    rg:AddPass{
        name = "Clear",
        color_attachments = {
            { handle = output, load = "clear", store = "store", clear = self.background },
        },
        render_pass = true,
        execute = function(cmd: RenderCommandTable)
            cmd:SetViewport()
        end,
    }
    rg:Build(output)
end

return Pipeline
```

The [builtin pipeline](../builtin_assets/pipeline/default_pipeline.luau)
uses shadow cascades, lighting, bloom and an optional GUI overlay. Framework
supplies these fields when building the graph.

| Field | Host setting |
| --- | --- |
| `self.background` | Linear RGBA from `SetPipelineBackgroundColor`, with alpha 1 |
| `self.skip` | `MainClass::DiagnosticSkip` flags |
| `self.gui_overlay` | `SetPipelineGuiOverlay(true)` when the host prepares ImGui draw data and its backend |

## Resource order

Declare a transient producer before its first consumer. A later write cannot
satisfy an earlier read. Each read observes the last stored version at that
point in declaration order. A replacement waits for all readers of the old
version. To consume an existing external value, import it with its prior access.
A clear needs no previous contents. A load requires a stored result and a
discard invalidates it. For example, declare geometry before sampling its
color in lighting, then load the lighting result for the GUI.

## Depth and stencil

Request `Depth24PlusStencil8` for a combined attachment. Use `load` and
`store` for depth and `stencil_load` and `stencil_store` for stencil. The
`clear` table accepts `depth` and `stencil`. A combined target needs explicit
stencil intent. For a read-only pass set both `depth_read_only` and
`stencil_read_only` to true and leave both actions at load/store. Mixed
read-only modes are unsupported. A sampled depth use must also appear in
`images` with `shader_sampled`. Read it through a samplerless 2D texture
using an exact texel fetch. Ordinary D32 shadow maps retain their comparison sampler.

## Callback lifetime

Use `rg` within `BuildGraph` and `cmd` within the current `execute` call.
Pass callbacks can capture resource handles for the lifetime of their graph.
See the [Luau declarations](../engine/Framework/Script/Luau/RenderPipeline.d.luau) for
the builder and command APIs.

If a callback fails, Framework logs the error and disables that callback for
the graph's lifetime. Recorded commands, other passes and future frames continue.

Release host-owned graphs before [Framework shutdown](system_management.md#lifetime).
`MainClass` releases the installed graph while its VM is alive.
