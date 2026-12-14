# Render pipelines as scripts

A level can own its frame graph, and so does the engine's default one: instead of
a hardcoded builder choosing the passes, a script asset declares the textures,
buffers, passes and per-pass commands, and the compiled graph is installed
through `MainClass::SetRenderGraph`.

The graph compiler keeps every hard part: topological ordering, barrier
synthesis, transient materialization and lifetime, and the present texture's
final access. A script never authors synchronization.

## Where it lives

| Piece | File |
| --- | --- |
| Builder and command facade | `engine/Framework/Script/Render/RenderGraphFacade.{h,cpp}` |
| Pipeline-script kind | `RenderPipelineScript::BuildFromAsset` (same files) |
| Shipped default pipeline | `builtin_assets/pipeline/default_pipeline.asset` (source: `default_pipeline.0.luau`) |
| Facade declarations | `engine/Script/luau/RenderPipeline.d.luau` |
| Default install | `MainClass::InstallDefaultPipeline` |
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

## What the host gives a script

The script reads host configuration as ordinary fields on `self`:

| Field | Meaning |
| --- | --- |
| `self.background` | `{ r, g, b, a }` (linear) — `MainClass::SetPipelineBackgroundColor` |
| `self.skip` | `MainClass::DiagnosticSkip` bits, for bisecting a frame |
| `self.gui_overlay` | whether the host draws an ImGui overlay — `MainClass::SetPipelineGuiOverlay` |

A script may ignore all three; the shipped default pipeline honours them, which
is why a diagnostic run and the ImGui overlay behave the same whichever pipeline
is installed. `gui_overlay` is a host statement, not "a GUI system exists": a
windowed run that never creates the ImGui backend owns a `GUISystem` it cannot
draw with, and such a host leaves the field false so the script declares no
overlay pass.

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

## Installing a pipeline

Three ways, all through the same seam:

1. **The default.** `MainClass::InstallDefaultPipeline()` builds the graph from
   `builtin://pipeline/default_pipeline.asset` and installs it. An app calls this
   once after the builtin assets load and the script runtime is up. It is the
   engine default, and it is a script: there is no C++ default pipeline.
2. **The level's choice.** Set `LevelAsset::pipeline_script` to a `ScriptAsset`
   whose class defines `BuildGraph`; loading the level installs that graph.
3. **Whatever the host built itself.** `MainClass::SetRenderGraph` still takes
   any compiled graph.

Hosts install in that order of precedence: a level that named a script wins,
otherwise the app installs the default. `MainClass::HasRenderGraph()` tells them
which case they are in.

MainClass::Initialize registers engine types, calls the optional application type
registration callback, then starts ScriptSystem and its Framework bindings. Load
builtin assets and set the background and GUI options before LoadProject. A level
can install its own script during loading. InstallDefaultPipeline only when no
graph is installed. A failed replacement preserves both graph and present handle.

Drain the GPU and release host-owned graphs and widgets before MainClass::Shutdown.
Framework retires the installed graph and all scenes before it closes the VM.

## Replacing the default with your own

Import a `.luau` file (the importer creates a `ScriptAsset` from it), point a
level's `pipeline_script` at it, and it replaces the engine default for that
level. Use `builtin_assets/pipeline/default_pipeline.0.luau` as the reference
implementation; `luau_analyze_pipeline_scripts` type-checks it on every native
test run, and `test/engine/headless/default_pipeline_test` holds it to the pass
structure the C++ default used to build.

## Verification

- `default_pipeline_test` (headless, Vulkan): the builtin asset registers and
  loads, the graph it builds matches the recorded pass structure, the diagnostic
  skip and GUI-overlay options change that structure as documented, and the
  graph records and presents three frames.
- `script_pipeline_test`: the facade itself — a script pipeline against a C++
  twin, atomic installation, pass-error containment.
- `luau_analyze_pipeline_scripts`: the shipped pipeline against the engine and
  facade declarations, as a CI gate.

A hosted run still owes manual acceptance: a windowed visual A/B of the script
pipeline against a capture of the previous C++ default, and a Vulkan validation
run across a window resize. The headless suite records frames with validation
enabled, but neither a window resize nor a human comparison is automated.
