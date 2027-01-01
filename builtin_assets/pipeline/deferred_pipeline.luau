-- Opaque deferred frame. Model routing is shared by the geometry and lighting templates.

--!strict

local Pipeline = {}

-- Bit values follow MainClass::DiagnosticSkip.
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

    local function target(name: string, format: string)
        return rg:CreateTexture{
            width = 1, height = 1, format = format, resizable = true, name = name,
        }
    end

    local base = target("Base", "R8G8B8A8UNorm")
    local surface = target("Surface", "R8G8B8A8UNorm")
    local geometry = target("Geometry", "R8G8B8A8UNorm")
    local radiance = target("Radiance", "R11G11B10UFloat")
    local depth = target("Scene depth", "Depth24PlusStencil8")
    local hdr = target("HDR Color", "R11G11B10UFloat")
    local final = target("Final Color", "R8G8B8A8UNorm")
    local matrices = rg:ImportModelMatrices()
    local shadows = rg:AddShadowCascadePasses(shadow_passes, shadow_draws)
    local background = self.background or { r = 0, g = 0, b = 0, a = 1 }

    rg:AddPass{
        name = "GBuffer", affinity = "graphics", render_pass = true,
        buffers = { { matrices, "shader_read" } },
        color_attachments = {
            { handle = base, load = "clear", store = "store" },
            { handle = surface, load = "clear", store = "store" },
            { handle = geometry, load = "clear", store = "store" },
            { handle = radiance, load = "clear", store = "store" },
        },
        depth_attachment = {
            handle = depth, load = "clear", store = "store", stencil_load = "clear", stencil_store = "store",
            clear = { depth = 1, stencil = 0 },
        },
        execute = function(cmd: RenderCommandTable)
            if cmd:UseActiveCamera() then
                cmd:DrawRenderers("GBuffer")
            end
        end,
    }

    local reads: {RenderAccessPair} = {
        { base, "shader_sampled" }, { surface, "shader_sampled" },
        { geometry, "shader_sampled" }, { radiance, "shader_sampled" }, { depth, "shader_sampled" },
    }
    for _, shadow in ipairs(shadows) do
        table.insert(reads, { shadow, "shader_sampled" })
    end
    local inputs: { [string]: { image: number?, buffer: number? } } = {
        gBase = { image = base }, gSurface = { image = surface }, gGeometry = { image = geometry },
        gRadiance = { image = radiance }, sceneDepth = { image = depth },
    }
    rg:AddPass{
        name = "Deferred Lighting", affinity = "graphics", render_pass = true,
        images = reads,
        color_attachments = { { handle = hdr, load = "clear", store = "store", clear = background } },
        depth_attachment = { handle = depth, depth_read_only = true, stencil_read_only = true },
        execute = function(cmd: RenderCommandTable)
            if not cmd:UseActiveCamera() then
                return
            end
            -- Low stencil nibble: 0 background, 1 PBR, 2 Blinn-Phong.
            cmd:DrawFullscreen("builtin://material_templates/PBRLightingTemplate.asset", inputs)
            cmd:DrawFullscreen("builtin://material_templates/BlinnPhongLightingTemplate.asset", inputs)
        end,
    }

    rg:AddPass{
        name = "Skybox", affinity = "graphics", render_pass = true,
        color_attachments = { { handle = hdr, load = "load", store = "store" } },
        depth_attachment = {
            handle = depth, load = "load", store = "dontcare", stencil_load = "load", stencil_store = "dontcare",
        },
        execute = function(cmd: RenderCommandTable)
            if cmd:UseActiveCamera() then
                cmd:Skybox()
            end
        end,
    }

    if compute_passes then
        rg:AddPass{
            name = "Bloom FX pass", affinity = "compute",
            images = { { hdr, "shader_sampled" }, { final, "shader_write" } },
            execute = function(cmd: RenderCommandTable)
                local width, height = cmd:TextureExtent(hdr)
                cmd:Dispatch("builtin://shaders/bloom.comp.asset", {
                    inputImage = { image = hdr }, outputImage = { image = final },
                }, math.ceil(width / 16), math.ceil(height / 16), 1)
            end,
        }
    else
        rg:AddPass{
            name = "Resolve Color", affinity = "graphics", render_pass = true,
            images = { { hdr, "shader_sampled" } },
            color_attachments = { { handle = final, load = "clear", store = "store" } },
            execute = function(cmd: RenderCommandTable)
                cmd:DrawFullscreen("builtin://material_templates/FullscreenCopyTemplate.asset", {
                    inputImage = { image = hdr },
                })
            end,
        }
    end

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
