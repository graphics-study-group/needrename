#ifndef PIPELINE_RENDERGRAPH2_RENDERGRAPHPASS_INCLUDED
#define PIPELINE_RENDERGRAPH2_RENDERGRAPHPASS_INCLUDED

#include "Render/render_export.h"
#include "Rhi/Command/CommandEncoder.h"
#include <functional>
#include <unordered_map>

#include "Render/Pipeline/RenderGraph/RGAttachmentDesc.h"
#include "Rhi/Device/MemoryAccessTypes.h"

namespace vk {
    struct CommandBuffer;
}

namespace Engine {
    class RenderGraph;
    class CommandBuffer;

    enum class RenderGraphPassAffinity {
        None,
        Graphics,
        Compute,
        Transfer
    };

    /**
     * @brief A pass in RenderGraph.
     *
     * @see `Engine::RenderGraphPassBuilder`
     * The builder should be used instead of manually constructing this struct.
     */
    struct RENDER_API RenderGraphPass {
        // Metadata
        std::string name{};
        /// If a render graph has side effects, it will never be culled from
        /// the final render graph. Its dependencies will always be respected.
        bool has_side_effects{true};
        RenderGraphPassAffinity affinity{}, actual_type{};

        // Actual pass function
        std::function<void(Rhi::CommandEncoder &, const RenderGraph &)> pass_function{};

        // Access registry
        std::unordered_map<RGTextureHandle, Rhi::MemoryAccessTypeImageBits> image_access{};
        std::unordered_map<RGBufferHandle, Rhi::MemoryAccessTypeBuffer> buffer_access{};

        // Attachments
        std::vector<RGAttachmentDesc2> color_attachments;
        RGAttachmentDesc2 depth_attachment;
    };

    /**
     * @brief Helper for building a pass of the render graph.
     */
    class RENDER_API RenderGraphPassBuilder {
        RenderSystem &system;
        RenderGraphPass pass{};

    public:
        RenderGraphPassBuilder(RenderSystem &system) : system(system) {};

        RenderGraphPassBuilder &SetName(std::string name) noexcept {
            pass.name = name;
            return *this;
        }

        /**
         * @brief Set up the pass function.
         *
         * The pass receives a unified CommandBuffer that supports graphics,
         * compute, and transfer operations.
         *
         * The actual_type of the pass is set based on `affinity`:
         *   - Graphics → actual_type = Graphics
         *   - Compute  → actual_type = Compute
         *   - Transfer → actual_type = Transfer
         *
         * You must call `SetAffinity()` before this method,
         * or the default (Graphics) will be used.
         */
        RenderGraphPassBuilder &SetPassFunction(std::function<void(CommandBuffer &, const RenderGraph &)> f) noexcept;

        /**
         * @brief Set affinity of the pass.
         *
         * Affinity determines which Vulkan queue family the workload is
         * intended for (graphics, compute, or transfer), enabling async
         * compute overlap when implemented.
         *
         * @note CURRENT LIMITATION: The RenderGraphBuilder correctly detects
         * cross-queue dependencies, splits passes at affinity boundaries, and
         * computes signal_stage / wait_stage, but RenderGraph::Execute still
         * serializes everything onto a single graphics command buffer.
         * Setting a non-Graphics affinity is safe but has no runtime effect
         * on queue selection yet.
         *
         * Typically you want all workloads to be distributed synchronously onto
         * the Graphics core if you don't know what you are doing, which is the
         * default behavior.
         * Asynchronous Compute, if implemented badly, could harm overall
         * performance instead.
         *
         * @see Here are some references on Asynchronous Compute:
         * https://developer.nvidia.com/blog/advanced-api-performance-async-compute-and-overlap/
         * https://gpuopen.com/learn/concurrent-execution-asynchronous-queues/
         */
        RenderGraphPassBuilder &SetAffinity(RenderGraphPassAffinity affinity) noexcept {
            pass.affinity = affinity;
            return *this;
        }

        /**
         * @brief Mark an image for access.
         */
        RenderGraphPassBuilder &UseImage(RGTextureHandle handle, Rhi::MemoryAccessTypeImageBits access) noexcept {
            pass.image_access[handle] = access;
            return *this;
        }

        /**
         * @brief Mark a buffer for access.
         *
         * Each declared handle receives its own buffer memory barrier, derived
         * from that handle's previous and current declared accesses. A handle
         * that refers to a transient buffer and one that refers to an imported
         * buffer follow the same precise path.
         *
         * Handle zero remains the global-access escape hatch, and is what
         * `SetGlobalAccess` declares: it names no buffer, so it is emitted as a
         * whole-scope memory barrier in addition to the per-handle ones.
         */
        RenderGraphPassBuilder &UseBuffer(RGBufferHandle handle, Rhi::MemoryAccessTypeBuffer access) noexcept {
            pass.buffer_access[handle] = access;
            return *this;
        }

        /**
         * @brief Set up a global access flag.
         *
         * Used to synchronize global scope accesses. This is typically carried
         * out by a semaphore or a memory barrier.
         *
         * Implementationwise, it is marked by a special resource handle zero.
         */
        RenderGraphPassBuilder &SetGlobalAccess(Rhi::MemoryAccessTypeBuffer access) noexcept {
            pass.buffer_access[static_cast<RGBufferHandle>(0)] = access;
            return *this;
        }

        /**
         * @brief Append a new color attachment.
         *
         * Swizzle of the subresource view will be set to identity.
         * sRGB colorspace conversion is respected.
         *
         * This attachment will be automatically marked for read and write.
         */
        RenderGraphPassBuilder &AppendColorAttachment(RGAttachmentDesc2 attachment) noexcept {
            attachment.range.swizzle_and_srgb.r = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            attachment.range.swizzle_and_srgb.g = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            attachment.range.swizzle_and_srgb.b = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            attachment.range.swizzle_and_srgb.a = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            pass.color_attachments.push_back(attachment);
            pass.image_access[attachment.rt_handle] = Rhi::MemoryAccessTypeImageBits::ColorAttachmentDefault;
            return *this;
        }

        /**
         * @brief Set depth stencil attachment.
         *
         * Swizzle of the subresource view will be set to identity.
         * sRGB colorspace conversion is respected.
         *
         * This attachment will be automatically marked for read and write.
         */
        RenderGraphPassBuilder &SetDepthStencilAttachment(RGAttachmentDesc2 attachment) noexcept {
            attachment.range.swizzle_and_srgb.r = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            attachment.range.swizzle_and_srgb.g = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            attachment.range.swizzle_and_srgb.b = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            attachment.range.swizzle_and_srgb.a = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            pass.depth_attachment = attachment;
            pass.image_access[attachment.rt_handle] = Rhi::MemoryAccessTypeImageBits::DepthStencilAttachmentDefault;
            return *this;
        }

        /**
         * @brief Wrap the rasterizer pass function between render pass
         * beginning and ending commands.
         *
         * You should only call this method after all attachments and the pass
         * function are specified.
         *
         * Rendering area is determined by the size of the smallest color
         * attachment.
         */
        RenderGraphPassBuilder &WrapRenderPass() noexcept;

        [[nodiscard]]
        RenderGraphPass Get() noexcept {
            return pass;
        }
    };
} // namespace Engine

#endif // PIPELINE_RENDERGRAPH2_RENDERGRAPHPASS_INCLUDED
