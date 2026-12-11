-- The engine's default frame pipeline, authored as a script.
--
-- The script is the asset `builtin://pipeline/default_pipeline.asset`; this file is
-- its readable source sidecar. It builds what the engine used to build in C++
-- (`ComplexRenderGraphBuilder`, deleted): shadow cascades, the main lit pass, bloom,
-- and the optional GUI overlay, with the same diagnostic toggles. A host installs it
-- with `MainClass::InstallDefaultPipeline()`; a level can name its own instead.
--
-- The script only declares topology and records high-level commands. Barrier
-- synthesis, transient lifetimes and the present texture's final access stay with
-- the graph compiler, and nothing here can touch a barrier, a descriptor set or the
-- frame lifecycle.

--!strict

local Pipeline = {}

-- Mirrors `MainClass::DiagnosticSkip`: a host may leave parts of the frame out.
-- (Luau has no bitwise operators; the bit library is part of the runtime's stdlib.)
local function skip_flag(mask, bit)
    if mask == nil then
        return false
    end
    return bit32.band(mask, bit) ~= 0
end

function Pipeline:BuildGraph(rg: RenderGraphBuilder)
    local skip = self.skip
    local shadow_passes = not skip_flag(skip, 8) -- ShadowPasses
    local shadow_draws = not skip_flag(skip, 32) -- ShadowDraws
    local compute_passes = not skip_flag(skip, 16) -- ComputePasses

    -- Every texture the frame uses is resizable: its declared size follows the
    -- window through the RTT manager, so a resize needs no rebuild here.
    local hdr = rg:CreateTexture{
        width = 1, height = 1, format = "R11G11B10UFloat", resizable = true, name = "HDR Color",
    }
    local depth = rg:CreateTexture{
        width = 1, height = 1, format = "D32SFLOAT", resizable = true, name = "Depth",
    }
    local final = rg:CreateTexture{
        width = 1, height = 1, format = "R8G8B8A8UNorm", resizable = true, name = "Final Color",
    }

    -- The shadow slots are imported unconditionally (the helper does that), so a
    -- light appearing later needs no graph rebuild.
    local model_matrices = rg:ImportModelMatrices()
    local shadow_maps = rg:AddShadowCascadePasses(shadow_passes, shadow_draws)

    local background = self.background or { r = 0.0, g = 0.0, b = 0.0, a = 1.0 }

    local lit_images = {}
    for index, shadow_map in ipairs(shadow_maps) do
        lit_images[index] = { shadow_map, "shader_sampled" }
    end

    rg:AddPass{
        name = "Main Lit pass",
        affinity = "graphics",
        images = lit_images,
        buffers = {
            { model_matrices, "shader_read" },
        },
        color_attachments = {
            { handle = hdr, load = "clear", store = "store", clear = background },
        },
        depth_attachment = {
            handle = depth, load = "clear", store = "dontcare", clear = { depth = 1.0 },
        },
        render_pass = true,
        execute = function(cmd: RenderCommandTable)
            cmd:SetViewport()
            -- No active camera: the frame keeps the cleared attachments, exactly as
            -- the C++ pass does when the scene has none.
            if not cmd:UseActiveCamera() then
                return
            end
            cmd:DrawRenderers("Lit")
            cmd:Skybox()
        end,
    }

    if not compute_passes then
        rg:Build(final)
        return
    end

    rg:AddPass{
        name = "Bloom FX pass",
        affinity = "compute",
        images = {
            { hdr, "shader_sampled" },
            { final, "shader_write" },
        },
        execute = function(cmd: RenderCommandTable)
            local width, height = cmd:TextureExtent(hdr)
            cmd:Dispatch("builtin://shaders/bloom.comp.asset",
                {
                    inputImage = { image = hdr },
                    outputImage = { image = final },
                },
                math.floor(width / 16) + 1,
                math.floor(height / 16) + 1,
                1)
        end,
    }

    -- The GUI overlay exists only when the host has a GUI system; without one the
    -- graph ends at bloom, exactly like the C++ builder.
    if self.gui_overlay then
        rg:AddPass{
            name = "GUI Overlay pass",
            affinity = "graphics",
            images = {
                { final, "color_attachment" },
            },
            color_attachments = {
                { handle = final, load = "load", store = "store" },
            },
            render_pass = true,
            execute = function(cmd: RenderCommandTable)
                cmd:GUIDraw()
            end,
        }
    end

    rg:Build(final)
end

return Pipeline
