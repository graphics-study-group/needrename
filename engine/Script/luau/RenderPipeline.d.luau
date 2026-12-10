-- The render-graph facade a pipeline script builds against, for tooling.
--
-- This is the declaration half of the builder table and the command table the
-- engine hands a pipeline script (engine/Script/Render/RenderGraphFacade.cpp).
-- It states the high-level surface only: there is deliberately no barrier,
-- descriptor-set, frame-lifecycle or present-access entry point, so a script that
-- tries to author synchronization does not type-check.

export type RenderTextureDesc = {
    width: number,
    height: number,
    format: string?,
    dimensions: number?,
    depth: number?,
    mipmaps: number?,
    layers: number?,
    multisample: number?,
    cube: boolean?,
    resizable: boolean?,
    scale_x: number?,
    scale_y: number?,
    name: string?,
}

export type RenderAttachment = {
    handle: number,
    load: string?,
    store: string?,
    clear: { [string]: number }?,
}

export type RenderAccessPair = { number | string }

export type RenderPassSpec = {
    name: string,
    affinity: string?,
    images: { RenderAccessPair }?,
    buffers: { RenderAccessPair }?,
    depth_attachment: RenderAttachment?,
    render_pass: boolean?,
    execute: ((RenderCommandTable) -> ())?,
}

declare extern type RenderGraphBuilder with
    function CreateTexture(self, desc: RenderTextureDesc): number
    function CreateBuffer(self, usage: string, size: number, name: string?): number
    function ImportModelMatrices(self): number
    function ImportShadowCascade(self, slot: number): number
    -- The engine's own cascade helper: it imports every budgeted slot and adds one
    -- pass per slot, so the script owns where the cascades sit in the graph.
    function AddShadowCascadePasses(self, add_passes: boolean?, add_draws: boolean?): { number }
    function AddPass(self, spec: RenderPassSpec)
    -- Declares the texture the frame is presented from; the graph is installed by
    -- the engine once the script returns.
    function Build(self, present: number)
end

declare extern type RenderCommandTable with
    function SetViewport(self)
    -- Selects the world's active camera; false means the scene has none and the
    -- pass should record nothing.
    function UseActiveCamera(self): boolean
    function DrawRenderers(self, tag: string)
    function DrawMesh(self, tag: string, renderer_index: number)
    function Skybox(self)
    function GUIDraw(self)
    function BlitColor(self, source: number, destination: number)
    function Dispatch(self, shader_asset: string, resources: { [string]: any }, group_x: number, group_y: number?, group_z: number?)
    function TextureExtent(self, handle: number): (number, number)
end
