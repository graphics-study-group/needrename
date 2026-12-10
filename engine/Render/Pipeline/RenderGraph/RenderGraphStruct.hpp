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

    /**
     * @brief The structure of one pass, as the builder declared it.
     *
     * Names and declared accesses are what an equivalence check compares between two
     * graphs that should be the same pipeline: they are the builder's decisions, not
     * the compiler's reordering.
     */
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

        /// @brief The last access every texture sees in the compiled pass sequence.
        ///
        /// This is a product of compilation, not an authoring decision: the graph knows
        /// which pass touches a resource last, its author does not. Frame completion
        /// reads the present texture's entry instead of being told the value from
        /// outside, which is what lets a graph whose final pass varies (bloom, GUI
        /// overlay, a script-authored pipeline) stay correct without caller-side
        /// knowledge of its topology.
        std::unordered_map<RGTextureHandle, Rhi::MemoryAccessTypeImageBits> last_texture_access;

        std::unordered_map<RGTextureHandle, OwnedRenderTargetTextureVariant> transient_texture_storage;

        /// @brief Buffers the graph declared, materialized at compile time and owned here.
        ///
        /// The raw pointers in `buffer_mapping` point into this storage, which is
        /// why it is keyed the same way and lives as long as the graph does.
        std::unordered_map<RGBufferHandle, std::unique_ptr<Rhi::DeviceBuffer>> transient_buffer_storage;

        std::unordered_map<RGTextureHandle, RenderTargetTextureVariant> texture_mapping;

        std::unordered_map<RGBufferHandle, const Rhi::DeviceBuffer *> buffer_mapping;

        /// @brief The passes as declared, in declaration order.
        std::vector<RenderGraphPassSummary> pass_summaries{};

        RenderGraph2ExtraInfo() = default;
        RenderGraph2ExtraInfo(const RenderGraph2ExtraInfo &) = delete;
        RenderGraph2ExtraInfo &operator=(const RenderGraph2ExtraInfo &) = delete;
        RenderGraph2ExtraInfo(RenderGraph2ExtraInfo &&) noexcept = default;
        RenderGraph2ExtraInfo &operator=(RenderGraph2ExtraInfo &&) noexcept = default;
    };
} // namespace Engine

#endif // PIPELINE_RENDERGRAPH2_RENDERGRAPHSTRUCT
