#ifndef PIPELINE_RENDERGRAPH2_RENDERGRAPHBUILDER2
#define PIPELINE_RENDERGRAPH2_RENDERGRAPHBUILDER2

#include "Render/Resource/RenderTargetTexture.h"
#include "Render/render_export.h"
#include "Rhi/Device/MemoryAccessTypes.h"
#include "Rhi/Device/MemoryTypes.h"

#include <memory>

namespace Engine {
    namespace Rhi {
        class DeviceBuffer;
    }
    class RenderGraph;
    struct RenderGraphPass;
    class RenderSystem;
    struct RRTTHandle;

    /** @brief Declares resources and passes for compilation into a RenderGraph. */
    class RENDER_API RenderGraphBuilder {
        struct impl;
        RenderSystem &system;
        std::unique_ptr<impl> pimpl;

    public:
        /**
         * @brief Create a graph builder.
         *
         * @param system Renderer that will execute the graph.
         */
        RenderGraphBuilder(RenderSystem &system);
        ~RenderGraphBuilder();

        /**
         * @brief Import a persistent texture into the graph.
         *
         * @param texture Caller-owned render target.
         * @param prev_access Access preceding the graph.
         * @return A graph-local handle to the imported resource.
         */
        [[nodiscard]]
        RGTextureHandle ImportExternalResource(
            RenderTargetTexture &texture,
            Rhi::MemoryAccessTypeImageBits prev_access = Rhi::MemoryAccessTypeImageBits::None
        );

        /**
         * @brief Import a persistent texture into the graph.
         *
         * @param texture Resizable render target.
         * @param prev_access Access preceding the graph.
         * @return A graph-local handle to the imported resource.
         */
        [[nodiscard]]
        RGTextureHandle ImportExternalResource(
            RRTTHandle texture, Rhi::MemoryAccessTypeImageBits prev_access = Rhi::MemoryAccessTypeImageBits::None
        );

        /**
         * @brief Import a persistent buffer into the graph.
         *
         * @param buffer Caller-owned buffer.
         * @param prev_access Access preceding the graph.
         * @return A graph-local handle to the imported resource.
         */
        [[nodiscard]]
        RGBufferHandle ImportExternalResource(
            const Rhi::DeviceBuffer &buffer,
            Rhi::MemoryAccessTypeBuffer prev_access = {Rhi::MemoryAccessTypeBufferBits::None}
        );

        /**
         * @brief Declare a fixed-size transient buffer owned by the compiled graph.
         *
         * Use ImportExternalResource for data that persists across frames.
         * @param usage Buffer usage flags.
         * @param size Size in bytes.
         * @param name Debug label.
         * @return A graph-local buffer handle.
         */
        [[nodiscard]]
        RGBufferHandle RequestBuffer(Rhi::BufferType usage, size_t size, std::string_view name = "") noexcept;

        /**
         * @brief Declare a fixed-size transient render target.
         *
         * @param texture_description Texture properties.
         * @param sampler_description Sampling settings.
         * @param name Debug label.
         * @return A graph-local texture handle.
         */
        [[nodiscard]]
        RGTextureHandle RequestRenderTargetTexture(
            RenderTargetTexture::RenderTargetTextureDesc texture_description,
            RenderTargetTexture::SamplerDesc sampler_description,
            std::string_view name = ""
        ) noexcept;

        /**
         * @brief Declare a resizable transient render target.
         *
         * @param texture_description Texture properties.
         * @param sampler_description Sampling settings.
         * @param scale_x Width relative to the render extent.
         * @param scale_y Height relative to the render extent.
         * @param name Debug label.
         * @return A graph-local texture handle.
         */
        [[nodiscard]]
        RGTextureHandle RequestResizableRenderTargetTexture(
            RenderTargetTexture::RenderTargetTextureDesc texture_description,
            RenderTargetTexture::SamplerDesc sampler_description,
            float scale_x = 1.0f,
            float scale_y = 1.0f,
            std::string_view name = ""
        );

        /**
         * @brief Add a pass to the graph.
         *
         * @param pass Pass declaration and recording callback.
         */
        void AddPass(RenderGraphPass &&pass) noexcept;

        /**
         * @brief Compile the declared passes and resource dependencies.
         *
         * @return The graph that owns the transient resources.
         */
        std::unique_ptr<RenderGraph> BuildRenderGraph();
    };
} // namespace Engine

#endif // PIPELINE_RENDERGRAPH2_RENDERGRAPHBUILDER2
