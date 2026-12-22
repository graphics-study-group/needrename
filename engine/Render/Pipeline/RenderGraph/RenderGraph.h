#ifndef PIPELINE_RENDERGRAPH2_RENDERGRAPH2
#define PIPELINE_RENDERGRAPH2_RENDERGRAPH2

#include "Render/render_export.h"
#include "Rhi/Device/MemoryAccessTypes.h"

namespace vk {
    struct CommandBuffer;
}

namespace Engine {
    namespace Rhi {
        class DeviceBuffer;
    }

    class RenderGraphCompiledPass;
    struct RenderGraphPassSummary;
    class RenderGraph2ExtraInfo;
    struct PipelineRuntimeInfoPerRendering;

    enum class RGTextureHandle : int32_t;
    enum class RGBufferHandle : int32_t;

    /** @brief Compiled passes, resource synchronization and graph-owned transient resources. */
    class RENDER_API RenderGraph {
        struct impl;
        std::unique_ptr<impl> pimpl;

    public:
        /**
         * @brief Take ownership of a compiled graph.
         *
         * @param passes Ordered passes.
         * @param extra Resource mappings and synchronization data.
         */
        RenderGraph(std::vector<RenderGraphCompiledPass> &&passes, RenderGraph2ExtraInfo &&extra) noexcept;
        ~RenderGraph() noexcept;

        /**
         * @brief Synchronize an imported texture before this frame's passes.
         *
         * @param rt_handle Imported texture.
         * @param access External access before the graph.
         */
        void AddExternalInputDependency(RGTextureHandle rt_handle, Rhi::MemoryAccessTypeImageBits access);

        /**
         * @brief Synchronize an imported texture after this frame's passes.
         *
         * @param rt_handle Imported texture.
         * @param access External access after the graph.
         */
        void AddExternalOutputDependency(RGTextureHandle rt_handle, Rhi::MemoryAccessTypeImageBits access);

        /**
         * @brief Resolve a transient or imported texture at its current size.
         *
         * @param handle Texture handle in this graph.
         * @return A borrowed texture or nullptr for an unknown handle.
         */
        RenderTargetTexture *GetInternalTextureResource(RGTextureHandle handle) const noexcept;

        /**
         * @brief Resolve a transient or imported buffer.
         *
         * @param handle Buffer handle in this graph.
         * @return A borrowed buffer or nullptr for an unknown handle.
         */
        const Rhi::DeviceBuffer *GetInternalBufferResource(RGBufferHandle handle) const noexcept;

        /**
         * @brief Query the final texture access in compiled pass order.
         *
         * @param handle Texture handle in this graph.
         * @return The last declared access, or MemoryAccessTypeImageBits::None for an unused texture.
         */
        Rhi::MemoryAccessTypeImageBits GetTextureLastAccess(RGTextureHandle handle) const noexcept;

        /** @brief Get pipeline information for the current pass or subpass. */
        const PipelineRuntimeInfoPerRendering &GetCurrentPassRuntimeInfo() const noexcept;

        /**
         * @brief Record one compiled pass.
         *
         * @param pass Compiled pass index.
         * @param encoder Destination command encoder.
         */
        void Record(uint32_t pass, Rhi::CommandEncoder &encoder) const;

        /**
         * @brief Record and consume this frame's external input dependencies.
         *
         * @param encoder Destination command encoder.
         */
        void RecordPrePass(Rhi::CommandEncoder &);

        /**
         * @brief Record and consume this frame's external output dependencies.
         *
         * @param encoder Destination command encoder.
         */
        void RecordPostPass(Rhi::CommandEncoder &);

        /**
         * @brief Record all passes serially.
         *
         * @param encoder Destination command encoder.
         */
        void RecordAllPasses(Rhi::CommandEncoder &);

        /** @brief Count the compiled passes. */
        [[nodiscard]]
        uint32_t GetNumPasses() const noexcept;

        /** @brief Get pass names and resource accesses in declaration order. */
        [[nodiscard]]
        const std::vector<RenderGraphPassSummary> &GetPassSummaries() const noexcept;

        /**
         * @brief Record the graph into the active frame command buffer.
         *
         * The host calls BeginMainCommandBuffer before recording and CompleteFrame afterwards.
         * @param system Renderer managing the current frame.
         */
        void RecordIntoMainCommandBuffer(RenderSystem &system);
    };
} // namespace Engine

#endif // PIPELINE_RENDERGRAPH2_RENDERGRAPH2
