#ifndef PIPELINE_RENDERGRAPH2_RENDERGRAPHSTRUCT
#define PIPELINE_RENDERGRAPH2_RENDERGRAPHSTRUCT

#include <functional>
#include <memory>
#include <vector>
#if defined(ENGINE_RHI_BACKEND_VULKAN)
#include <vulkan/vulkan.hpp>
#endif

#include "Render/Pipeline/PipelineRuntimeInfo.h"
#include "Render/RenderSystem/ResizableRTTManager.h"
#include "Rhi/Buffer/DeviceBuffer.h"
#include "Rhi/Command/CommandEncoder.h"
#include "Rhi/Device/MemoryAccessTypes.h"

namespace Engine {
    class RenderGraph;
    class RenderTargetTexture;

    using RenderTargetTextureVariant = std::variant<RenderTargetTexture *, RRTTHandle>;
    using OwnedRenderTargetTextureVariant = std::variant<std::unique_ptr<RenderTargetTexture>, RRTTHandle>;

    /**
     * @brief Visitor for render target textures.
     */
    struct RENDER_API RenderTargetTextureVariantVisitor {
        RenderTargetTexture *operator()(RenderTargetTexture *p) {
            return p;
        }

        RenderTargetTexture *operator()(RRTTHandle h) {
            return &h.Resolve();
        }
    };

    /**
     * @brief Compiled render graph passes.
     *
     * Each pass corresponds to one command buffer and one submission. Multiple
     * render passes may be merged into one render graph pass after compilation.
     */
    struct RENDER_API RenderGraphCompiledPass {
#if defined(ENGINE_RHI_BACKEND_VULKAN)
        vk::PipelineStageFlags2 wait_stage{}, signal_stage{};
#endif

        struct RENDER_API Subpass {
#if defined(ENGINE_RHI_BACKEND_VULKAN)
            // Barrier state is what the Vulkan backend records. The graph still computes ordering
            // on the other backend - the lists below are simply not part of it there, because the
            // standard interface derives transitions from how each pass uses its resources.
            std::vector<std::pair<RGTextureHandle, vk::ImageMemoryBarrier2>> image_barriers{};
            std::vector<std::pair<RGBufferHandle, vk::BufferMemoryBarrier2>> buffer_barriers{};
            vk::MemoryBarrier2 global_memory_barrier{};
#endif

            PipelineRuntimeInfoPerRendering per_rendering_info{};

            std::function<void(Rhi::CommandEncoder &, const RenderGraph &rg)> pass_work{};
        };
        std::vector<Subpass> subpasses{};
    };

    /** @brief Pass name and resource accesses in the graph declaration. */
    struct RENDER_API RenderGraphPassSummary {
        std::string name{};
        std::vector<std::pair<RGTextureHandle, Rhi::MemoryAccessTypeImageBits>> image_accesses{};
        std::vector<std::pair<RGBufferHandle, Rhi::MemoryAccessTypeBuffer>> buffer_accesses{};
    };

    /**
     * @brief Extra info used for constructing a render graph.
     */
    struct RENDER_API RenderGraph2ExtraInfo {
        std::unordered_map<RGTextureHandle, Rhi::MemoryAccessTypeImageBits> first_persistent_texture_access,
            last_persistent_texture_access;

        /** @brief Final access of each texture in compiled pass order. */
        std::unordered_map<RGTextureHandle, Rhi::MemoryAccessTypeImageBits> last_texture_access;

        std::unordered_map<RGTextureHandle, OwnedRenderTargetTextureVariant> transient_texture_storage;

        /** @brief Transient buffers owned by the graph. */
        std::unordered_map<RGBufferHandle, std::unique_ptr<Rhi::DeviceBuffer>> transient_buffer_storage;

        std::unordered_map<RGTextureHandle, RenderTargetTextureVariant> texture_mapping;

        std::unordered_map<RGBufferHandle, const Rhi::DeviceBuffer *> buffer_mapping;

        /** @brief Passes in declaration order. */
        std::vector<RenderGraphPassSummary> pass_summaries{};

        RenderGraph2ExtraInfo() = default;
        RenderGraph2ExtraInfo(const RenderGraph2ExtraInfo &) = delete;
        RenderGraph2ExtraInfo &operator=(const RenderGraph2ExtraInfo &) = delete;
        RenderGraph2ExtraInfo(RenderGraph2ExtraInfo &&) noexcept = default;
        RenderGraph2ExtraInfo &operator=(RenderGraph2ExtraInfo &&) noexcept = default;
    };
} // namespace Engine

#endif // PIPELINE_RENDERGRAPH2_RENDERGRAPHSTRUCT
