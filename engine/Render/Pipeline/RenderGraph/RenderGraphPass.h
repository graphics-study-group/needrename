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

    /** @brief Workload type used to plan pass dependencies. */
    enum class RenderGraphPassAffinity {
        None,
        Graphics,
        Compute,
        Transfer
    };

    /** @brief Resource accesses, attachments and recording callback for one pass. */
    struct RENDER_API RenderGraphPass {
        std::string name{};
        /** @brief Marks a pass whose effects require execution. */
        bool has_side_effects{true};
        RenderGraphPassAffinity affinity{}, actual_type{};

        std::function<void(Rhi::CommandEncoder &, const RenderGraph &)> pass_function{};

        std::unordered_map<RGTextureHandle, Rhi::MemoryAccessTypeImageBits> image_access{};
        std::unordered_map<RGBufferHandle, Rhi::MemoryAccessTypeBuffer> buffer_access{};

        std::vector<RGAttachmentDesc2> color_attachments;
        RGAttachmentDesc2 depth_attachment;
    };

    /** @brief Declares one render graph pass. */
    class RENDER_API RenderGraphPassBuilder {
        RenderSystem &system;
        RenderGraphPass pass{};

    public:
        /**
         * @brief Create a pass builder.
         *
         * @param system Renderer for the pass.
         */
        RenderGraphPassBuilder(RenderSystem &system) : system(system) {};

        /**
         * @brief Label the pass.
         *
         * @param name Diagnostic label.
         * @return This pass builder.
         */
        RenderGraphPassBuilder &SetName(std::string name) noexcept {
            pass.name = name;
            return *this;
        }

        /**
         * @brief Set the recording callback using the selected affinity.
         *
         * @param f Callback for the current command buffer and graph.
         * @return This pass builder.
         */
        RenderGraphPassBuilder &SetPassFunction(std::function<void(CommandBuffer &, const RenderGraph &)> f) noexcept;

        /**
         * @brief Select the workload before setting the recording callback.
         *
         * Affinity guides dependency planning. The main frame records passes serially.
         * @param affinity Graphics, compute or transfer workload. Graphics is the default.
         * @return This pass builder.
         */
        RenderGraphPassBuilder &SetAffinity(RenderGraphPassAffinity affinity) noexcept {
            pass.affinity = affinity;
            return *this;
        }

        /**
         * @brief Declare image access for this pass.
         *
         * @param handle Graph texture.
         * @param access Access required by this pass.
         * @return This pass builder.
         */
        RenderGraphPassBuilder &UseImage(RGTextureHandle handle, Rhi::MemoryAccessTypeImageBits access) noexcept {
            auto &roles = pass.image_access[handle];
            roles = static_cast<Rhi::MemoryAccessTypeImageBits>(static_cast<int>(roles) | static_cast<int>(access));
            return *this;
        }

        /**
         * @brief Declare buffer access for this pass.
         *
         * The graph synchronizes each buffer independently.
         * @param handle Transient or imported buffer, or zero for global access.
         * @param access Access required by this pass.
         * @return This pass builder.
         */
        RenderGraphPassBuilder &UseBuffer(RGBufferHandle handle, Rhi::MemoryAccessTypeBuffer access) noexcept {
            pass.buffer_access[handle] |= access;
            return *this;
        }

        /**
         * @brief Declare a memory dependency across all buffers.
         *
         * @param access Access required by this pass.
         * @return This pass builder.
         */
        RenderGraphPassBuilder &SetGlobalAccess(Rhi::MemoryAccessTypeBuffer access) noexcept {
            pass.buffer_access[static_cast<RGBufferHandle>(0)] = access;
            return *this;
        }

        /**
         * @brief Declare a colour attachment and its read/write access.
         *
         * @param attachment Target, view and load/store settings.
         * @return This pass builder.
         */
        RenderGraphPassBuilder &AppendColorAttachment(RGAttachmentDesc2 attachment) noexcept {
            attachment.range.swizzle_and_srgb.r = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            attachment.range.swizzle_and_srgb.g = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            attachment.range.swizzle_and_srgb.b = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            attachment.range.swizzle_and_srgb.a = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            pass.color_attachments.push_back(attachment);
            UseImage(attachment.rt_handle, Rhi::MemoryAccessTypeImageBits::ColorAttachmentDefault);
            return *this;
        }

        /**
         * @brief Declare a depth/stencil attachment and its read/write access.
         *
         * @param attachment Target, view and load/store settings.
         * @return This pass builder.
         */
        RenderGraphPassBuilder &SetDepthStencilAttachment(RGAttachmentDesc2 attachment) noexcept {
            attachment.range.swizzle_and_srgb.r = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            attachment.range.swizzle_and_srgb.g = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            attachment.range.swizzle_and_srgb.b = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            attachment.range.swizzle_and_srgb.a = Rhi::TextureSubresourceRange::SwizzleAndSrgb::ColorSwizzle::Identity;
            pass.depth_attachment = attachment;
            const auto &ops = attachment.aspects;
            UseImage(
                attachment.rt_handle,
                ops.depth_read_only && (!ops.stencil || ops.stencil_read_only)
                    ? Rhi::MemoryAccessTypeImageBits::DepthStencilAttachmentRead
                    : Rhi::MemoryAccessTypeImageBits::DepthStencilAttachmentDefault
            );
            return *this;
        }

        /**
         * @brief Wrap the configured graphics callback in a render pass.
         *
         * Set attachments and the callback first. Colour attachments bound the render area.
         * @return This pass builder.
         */
        RenderGraphPassBuilder &WrapRenderPass() noexcept;

        /** @brief Get a copy of the configured pass. */
        [[nodiscard]]
        RenderGraphPass Get() noexcept {
            return pass;
        }
    };
} // namespace Engine

#endif // PIPELINE_RENDERGRAPH2_RENDERGRAPHPASS_INCLUDED
