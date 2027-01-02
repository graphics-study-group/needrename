-- Framework provides the builder during BuildGraph and commands during each pass callback.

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
    stencil_load: string?,
    stencil_store: string?,
    depth_read_only: boolean?,
    stencil_read_only: boolean?,
    clear: { [string]: number }?,
}

export type RenderAccessPair = { number | string }

export type RenderPassSpec = {
    name: string,
    affinity: string?,
    images: { RenderAccessPair }?,
    buffers: { RenderAccessPair }?,
    color_attachments: { RenderAttachment }?,
    depth_attachment: RenderAttachment?,
    render_pass: boolean?,
    execute: ((RenderCommandTable) -> ())?,
}

declare extern type RenderGraphBuilder with
    function CreateTexture(self, desc: RenderTextureDesc): number
    function CreateBuffer(self, usage: string, size: number, name: string?): number
    function ImportModelMatrices(self): number
    function ImportShadowCascade(self, slot: number): number
    -- Returns all reserved shadow cascade handles.
    function AddShadowCascadePasses(self, add_passes: boolean?, add_draws: boolean?): { number }
    function AddSceneShadowPasses(self, add_passes: boolean?, add_draws: boolean?): { number }
    function AddPass(self, spec: RenderPassSpec)
    -- Select the texture to present.
    function Build(self, present: number)
end

declare extern type RenderCommandTable with
    function SetViewport(self)
    -- Returns true when the scene supplies an active camera.
    function UseActiveCamera(self): boolean
    function DrawRenderers(self, tag: string)
    function DrawMesh(self, tag: string, renderer_index: number)
    function Skybox(self)
    function GUIDraw(self)
    function BlitColor(self, source: number, destination: number)
    function DrawFullscreen(self, template_asset: string, resources: { [string]: { image: number?, buffer: number? } })
    function Dispatch(self, shader_asset: string, resources: { [string]: any }, group_x: number, group_y: number?, group_z: number?)
    function TextureExtent(self, handle: number): (number, number)
end
