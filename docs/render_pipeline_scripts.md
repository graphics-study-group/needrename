# Render pipeline scripts

A pipeline is a `ScriptAsset` that describes one frame. Framework runs its
`BuildGraph` method in the Pipeline VM. The render graph compiler orders passes,
manages transient resources and derives synchronization and final texture access.

## Host setup

1. Choose a ScriptAsset path or GUID in the host. With no selection, use
   `builtin://pipeline/deferred_pipeline.asset`. A project can mount its own
   script, for example `res://pipeline/studio.asset`.
2. Initialize Framework and load the required asset mounts. Set the background
   colour, diagnostic flags and GUI option before installation.
3. Pass the resolved asset reference to `MainClass::InstallPipelineScript`.
   For the builtin deferred fallback call `InstallDefaultPipeline()` if
   `HasRenderGraph()` is false. Report explicit selection failures.

Level loads leave the graph and output handle alone. Before resaving older
levels, move their `LevelAsset::m_pipeline_script` choice into host setup.
The legacy field is ignored on load and omitted on save.

`MainClass` installs the graph and its present handle together after compilation.
A failed install logs a critical error and preserves the active graph and handle.

## Writing a pipeline

Import a `.luau` module and select its asset in the host. This example clears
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

The [builtin forward pipeline](../builtin_assets/pipeline/forward_pipeline.luau)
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

## Fullscreen graphics

Declare a graphics pass with `render_pass = true`, a color attachment and
a sampled input in `images`. Inside the callback, a copy to an equally
sized RGBA8 target can use the builtin template.

```lua
cmd:DrawFullscreen("builtin://material_templates/FullscreenCopyTemplate.asset", {
    inputImage = { image = intermediate },
})
```

Like `Dispatch`, the table maps shader names to graph handles. Use
`{ buffer = handle }` for a reflected read-only buffer declared in `buffers`.
The current attachments receive fragment outputs. Each draw can select a
different template without clearing the previous draw. The active attachments
determine the viewport and scissor. An absent or mismatched binding fails
the callback. The template uses no mesh inputs and generates three vertices.

## Opaque deferred pipeline

Select `builtin://pipeline/deferred_pipeline.asset` with the same host API.
In PhysicsApp, install it after `Create` and before `CommitScene`.
The [Luau source](../builtin_assets/pipeline/deferred_pipeline.luau) requests
the `GBuffer` material tag, then uses two fullscreen templates in one pass.
The templates test stencil references 1 and 2 under mask 15. Missing writers
are skipped. Keep `Lit` for forward selection and `Shadowmap` for shadows.
Skipping compute selects a graphics resolve. GUI uses a load of the final
colour. See the [pixel layout and project example](../wiki/materials_and_render_pipelines.md#5-shader-contracts).

## Callback lifetime

Use `rg` within `BuildGraph` and `cmd` within the current `execute` call.
Pass callbacks can capture resource handles for the lifetime of their graph.
See the [Luau declarations](../engine/Framework/Script/Luau/RenderPipeline.d.luau) for
the builder and command APIs.

If a callback fails, Framework logs the error and disables that callback for
the graph's lifetime. Recorded commands, other passes and future frames continue.

Release host-owned graphs before [Framework shutdown](system_management.md#lifetime).
`MainClass` releases the installed graph while its VM is alive.
