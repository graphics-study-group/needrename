#include "RenderGraphBuilder.h"

#include <SDL3/SDL.h>
#include <format>
#include <unordered_set>

#include "Render/Pipeline/RenderGraph/RGAttachmentDesc.h"
#include "Render/Pipeline/RenderGraph/RenderGraph.h"
#include "Render/Pipeline/RenderGraph/RenderGraphPass.h"
#include "Render/Pipeline/RenderGraph/RenderGraphStruct.hpp"
#include "Render/RenderSystem/ResizableRTTManager.h"
#include "Rhi/Buffer/DeviceBuffer.h"
#if defined(ENGINE_RHI_BACKEND_VULKAN)
#include "Rhi/Backend/Vulkan/MemoryAccessHelper.hpp"
#include "Rhi/Backend/Vulkan/VulkanImageUtils.h"
#endif

namespace {
    // These four are properties of the seam's access bits, not of any backend: the graph uses
    // them to decide whether two passes conflict. They lived in the Vulkan memory helper because
    // that is where the transition code needed them first.
    constexpr bool HasReadAccess(Engine::Rhi::MemoryAccessTypeBuffer a) noexcept {
        return a.Test(Engine::Rhi::MemoryAccessTypeBufferBits::IndirectDrawRead)
               || a.Test(Engine::Rhi::MemoryAccessTypeBufferBits::IndexRead)
               || a.Test(Engine::Rhi::MemoryAccessTypeBufferBits::VertexRead)
               || a.Test(Engine::Rhi::MemoryAccessTypeBufferBits::ShaderRead)
               || a.Test(Engine::Rhi::MemoryAccessTypeBufferBits::ShaderSampled)
               || a.Test(Engine::Rhi::MemoryAccessTypeBufferBits::ShaderRandomRead)
               || a.Test(Engine::Rhi::MemoryAccessTypeBufferBits::TransferRead);
    }

    constexpr bool HasWriteAccess(Engine::Rhi::MemoryAccessTypeBuffer a) noexcept {
        return a.Test(Engine::Rhi::MemoryAccessTypeBufferBits::ShaderRandomWrite)
               || a.Test(Engine::Rhi::MemoryAccessTypeBufferBits::TransferWrite);
    }

    constexpr bool HasReadAccess(Engine::Rhi::MemoryAccessTypeImage a) noexcept {
        return a.Test(Engine::Rhi::MemoryAccessTypeImageBits::ColorAttachmentRead)
               || a.Test(Engine::Rhi::MemoryAccessTypeImageBits::DepthStencilAttachmentRead)
               || a.Test(Engine::Rhi::MemoryAccessTypeImageBits::TransferRead)
               || a.Test(Engine::Rhi::MemoryAccessTypeImageBits::ShaderSampledRead)
               || a.Test(Engine::Rhi::MemoryAccessTypeImageBits::ShaderRandomRead);
    }

    constexpr bool HasWriteAccess(Engine::Rhi::MemoryAccessTypeImage a) noexcept {
        return a.Test(Engine::Rhi::MemoryAccessTypeImageBits::ColorAttachmentWrite)
               || a.Test(Engine::Rhi::MemoryAccessTypeImageBits::DepthStencilAttachmentWrite)
               || a.Test(Engine::Rhi::MemoryAccessTypeImageBits::TransferWrite)
               || a.Test(Engine::Rhi::MemoryAccessTypeImageBits::ShaderRandomWrite);
    }

#if defined(ENGINE_RHI_BACKEND_VULKAN)
    constexpr vk::PipelineStageFlagBits2 AffinityToPipelineStage(Engine::RenderGraphPassAffinity affinity) {
        switch (affinity) {
            using enum Engine::RenderGraphPassAffinity;
        case Transfer:
            return vk::PipelineStageFlagBits2::eAllTransfer;
        case Graphics:
            return vk::PipelineStageFlagBits2::eAllGraphics;
        case Compute:
            return vk::PipelineStageFlagBits2::eComputeShader;
        default:
            // Virtual Source pass or unknown affinity — use the most
            // conservative stage so that barrier access flags are valid.
            return vk::PipelineStageFlagBits2::eAllCommands;
        }
    }

    constexpr vk::PipelineStageFlagBits2 GuessPipelineStageFromAccess(
        Engine::RenderGraphPassAffinity work_type, Engine::Rhi::MemoryAccessTypeImageBits access
    ) {
        switch (work_type) {
            using enum Engine::RenderGraphPassAffinity;

        case Transfer:
            return vk::PipelineStageFlagBits2::eAllTransfer;
        case Graphics:
            // While some transfer actions (e.g. blitting) requires working
            // on graphics queue, they are classified as transfer for
            // synchronization.
            if (access == Engine::Rhi::MemoryAccessTypeImageBits::TransferRead
                || access == Engine::Rhi::MemoryAccessTypeImageBits::TransferWrite) {
                return vk::PipelineStageFlagBits2::eAllTransfer;
            }
            return vk::PipelineStageFlagBits2::eAllGraphics;
        case Compute:
            return vk::PipelineStageFlagBits2::eComputeShader;
        default:
            // If this pass does not have work load, then it should be a
            // virtual pass. In this case, we have to guess its stage......
            switch (access) {
            case Engine::Rhi::MemoryAccessTypeImageBits::TransferRead:
            case Engine::Rhi::MemoryAccessTypeImageBits::TransferWrite:
                return vk::PipelineStageFlagBits2::eTransfer;
            case Engine::Rhi::MemoryAccessTypeImageBits::ColorAttachmentRead:
            case Engine::Rhi::MemoryAccessTypeImageBits::ColorAttachmentWrite:
            case Engine::Rhi::MemoryAccessTypeImageBits::DepthStencilAttachmentRead:
            case Engine::Rhi::MemoryAccessTypeImageBits::DepthStencilAttachmentWrite:
            case Engine::Rhi::MemoryAccessTypeImageBits::ColorAttachmentDefault:
            case Engine::Rhi::MemoryAccessTypeImageBits::DepthStencilAttachmentDefault:
                return vk::PipelineStageFlagBits2::eAllGraphics;
            default:
                // Being conservative here.
                return vk::PipelineStageFlagBits2::eAllCommands;
            }
        }
    }

#endif // ENGINE_RHI_BACKEND_VULKAN
    struct UsageCache {
        std::
            unordered_map<Engine::RGBufferHandle, std::vector<std::pair<uint32_t, Engine::Rhi::MemoryAccessTypeBuffer>>>
                buffer_usages{};
        std::unordered_map<
            Engine::RGTextureHandle,
            std::vector<std::pair<uint32_t, Engine::Rhi::MemoryAccessTypeImageBits>>>
            image_usages{};

        template <typename T>
        static bool less_by_pass_index(const std::pair<uint32_t, T> &lhs, const std::pair<uint32_t, T> &rhs) noexcept {
            return lhs.first < rhs.first;
        }

        void SortByPassIndex() noexcept {
            for (auto &[r, u] : buffer_usages) {
                std::sort(u.begin(), u.end(), less_by_pass_index<Engine::Rhi::MemoryAccessTypeBuffer>);
            }
            for (auto &[r, u] : image_usages) {
                std::sort(u.begin(), u.end(), less_by_pass_index<Engine::Rhi::MemoryAccessTypeImageBits>);
            }
        }
    };

    struct DependencyGraph {
        std::vector<std::unordered_set<uint32_t>> adjacent_list_out{};
        std::vector<std::unordered_set<uint32_t>> adjacent_list_in{};

        DependencyGraph(size_t size) noexcept {
            adjacent_list_out.resize(size);
            adjacent_list_in.resize(size);
        }

        void AddEdge(uint32_t from, uint32_t to) noexcept {
            adjacent_list_out[from].insert(to);
            adjacent_list_in[to].insert(from);
        }

        std::vector<uint32_t> TopologicalSort() const {
            std::vector<uint32_t> result;
            std::vector<uint32_t> in_degree; // work on a copy
            std::queue<uint32_t> q;

            in_degree.resize(adjacent_list_in.size());
            std::transform(
                adjacent_list_in.begin(),
                adjacent_list_in.end(),
                in_degree.begin(),
                [](const std::unordered_set<uint32_t> &edges) -> uint32_t { return edges.size(); }
            );

            for (uint32_t i = 0; i < adjacent_list_out.size(); ++i) {
                if (in_degree[i] == 0) q.push(i);
            }
            while (!q.empty()) {
                uint32_t u = q.front();
                q.pop();
                result.push_back(u);
                for (uint32_t v : adjacent_list_out[u]) {
                    if (--in_degree[v] == 0) q.push(v);
                }
            }

            // Report cycle found
            if (result.size() != adjacent_list_out.size()) {
                throw std::runtime_error("Dependency graph has a cycle.");
            }
            return result;
        }
    };
} // namespace

namespace Engine {
    struct RenderGraphBuilder::impl {
        std::vector<RenderGraphPass> passes{};

        // Imported and requested resources.
        struct ResourceStorage {
            int32_t resource_counter{0};

            struct TextureCreationInfo {
                std::string name{};
                RenderTargetTexture::RenderTargetTextureDesc t{};
                RenderTargetTexture::SamplerDesc s{};

                // negative scales imply no resizable RTT.
                float scale_x{-0.0f}, scale_y{-0.0f};
            };
            std::unordered_map<RGTextureHandle, TextureCreationInfo> texture_creation_info;

            struct BufferCreationInfo {
                Rhi::BufferType usage{};
                size_t size{0};
                std::string name{};
            };
            std::unordered_map<RGBufferHandle, BufferCreationInfo> buffer_creation_info;

            std::unordered_map<RGTextureHandle, RenderTargetTextureVariant> texture_mapping;
            std::unordered_map<RGBufferHandle, const Rhi::DeviceBuffer *> buffer_mapping;

            /**
             * @brief Materialize render target textures from the
             * `texture_creation_info`.
             */
            std::unordered_map<RGTextureHandle, OwnedRenderTargetTextureVariant> MaterializeRenderTargetTextures(
                RenderSystem &s
            ) const {
                std::unordered_map<RGTextureHandle, OwnedRenderTargetTextureVariant> ret{};
                for (const auto &[k, v] : texture_creation_info) {

                    if (v.scale_x < 0.0f || v.scale_y < 0.0f) {
                        ret[k] = RenderTargetTexture::CreateUnique(s.GetDeviceContext(), v.t, v.s, v.name);
                    } else {
                        ret[k] = s.GetResizableRTTManager().RequestRTT(v.t, v.s, v.scale_x, v.scale_y, v.name);
                    }
                }
                return ret;
            }

            std::unordered_map<RGBufferHandle, std::unique_ptr<Rhi::DeviceBuffer>> MaterializeRenderBuffers(
                RenderSystem &s
            ) const {
                std::unordered_map<RGBufferHandle, std::unique_ptr<Rhi::DeviceBuffer>> ret{};
                for (const auto &[k, v] : buffer_creation_info) {
                    ret[k] = Rhi::DeviceBuffer::CreateUnique(s.GetAllocatorState(), v.usage, v.size, v.name);
                }
                return ret;
            }
        } rs{};

        /**
         * @brief Discover usages to each resources.
         */
        UsageCache AnalysisUsage() const {
            UsageCache uc{};
            for (size_t i = 0; i < passes.size(); i++) {
                const auto &p = passes[i];
                for (const auto &[r, a] : p.image_access) {
                    uc.image_usages[r].push_back(std::make_pair(static_cast<uint32_t>(i), a));
                }
                for (const auto &[r, a] : p.buffer_access) {
                    uc.buffer_usages[r].push_back(std::make_pair(static_cast<uint32_t>(i), a));
                }
            }
            return uc;
        }

        /**
         * @brief Discover dependencies carried by render graph passes, and
         * build a dependency graph.
         */
        DependencyGraph AnalysisDependency(const UsageCache &usages) const {
            DependencyGraph dg{passes.size()};

            auto analyze = [&]<class Access>(auto handle, const auto &uses) {
                const auto id = static_cast<int32_t>(handle);
                bool valid = id <= 0;
                bool stencil_valid = valid;
                uint32_t writer = UINT32_MAX;
                std::vector<uint32_t> readers;
                for (const auto &[index, bits] : uses) {
                    const auto &pass = passes[index];
                    Access access{bits};
                    bool write = HasWriteAccess(access);
                    bool load = HasReadAccess(access);
                    bool store = true;
                    const char *kind = "buffer";
                    if constexpr (std::is_same_v<Access, Rhi::MemoryAccessTypeImage>) {
                        kind = "image";
                        using I = Rhi::MemoryAccessTypeImageBits;
                        if ((access.Test(I::ColorAttachmentDefault) || access.Test(I::DepthStencilAttachmentDefault))
                            && (access.Test(I::ShaderRandomDefault) || access.Test(I::TransferRead)
                                || access.Test(I::TransferWrite)))
                            throw std::runtime_error(
                                std::format("Pass '{}' has conflicting roles for image {}", pass.name, id)
                            );
                        if (write && access.Test(Rhi::MemoryAccessTypeImageBits::ShaderSampledRead))
                            throw std::runtime_error(std::format("Pass '{}' samples writable image {}", pass.name, id));
                        auto apply = [&](const RGAttachmentDesc2 &a) {
                            if (a.rt_handle != handle) return;
                            load = a.load_op == AttachmentUtils::LoadOperation::Load;
                            store = a.store_op == AttachmentUtils::StoreOperation::Store;
                        };
                        const auto &depth = pass.depth_attachment;
                        if (depth.rt_handle == handle) {
                            auto combined =
                                Rhi::HasStencilAspect(GetPerRenderingInfo(pass).depth_stencil_attachment_format);
                            auto &ops = depth.aspects;
                            auto preserve = [](auto load_op, auto store_op) {
                                return load_op == AttachmentUtils::LoadOperation::Load
                                       && store_op == AttachmentUtils::StoreOperation::Store;
                            };
                            if (combined != ops.stencil || (combined && ops.depth_read_only != ops.stencil_read_only)
                                || (ops.depth_read_only && !preserve(depth.load_op, depth.store_op))
                                || (ops.stencil_read_only && !preserve(ops.stencil_load, ops.stencil_store)))
                                throw std::runtime_error(
                                    std::format("Pass '{}' invalid depth/stencil actions on {}", pass.name, id)
                                );
                            if (combined) {
                                if (ops.stencil_load == AttachmentUtils::LoadOperation::Load && !stencil_valid)
                                    throw std::runtime_error(
                                        std::format("Pass '{}' reads undefined stencil {}", pass.name, id)
                                    );
                                stencil_valid = ops.stencil_store == AttachmentUtils::StoreOperation::Store;
                            }
                        }
                        if (depth.rt_handle == handle) kind = "depth";
                        apply(pass.depth_attachment);
                        for (const auto &a : pass.color_attachments) apply(a);
                    }
                    if (load && !valid)
                        throw std::runtime_error(std::format("Pass '{}' reads undefined {} {}", pass.name, kind, id));
                    if (writer != UINT32_MAX) dg.AddEdge(writer, index);
                    if (write) {
                        for (auto reader : readers) dg.AddEdge(reader, index);
                        readers.clear();
                        writer = index;
                        valid = store;
                    } else readers.push_back(index);
                }
            };
            for (const auto &[r, u] : usages.image_usages) analyze.operator()<Rhi::MemoryAccessTypeImage>(r, u);
            for (const auto &[r, u] : usages.buffer_usages) analyze.operator()<Rhi::MemoryAccessTypeBuffer>(r, u);
            return dg;
        }

        /**
         * @brief Build pipeline rendering info for a subpass
         */
        PipelineRuntimeInfoPerRendering GetPerRenderingInfo(const RenderGraphPass &subpass) const noexcept {
            PipelineRuntimeInfoPerRendering ret{};

            std::fill(ret.color_attachment_format, ret.color_attachment_format + 8, Rhi::ImageFormat::UNDEFINED);
            for (size_t i = 0; i < subpass.color_attachments.size(); i++) {
                Rhi::ImageFormat format;
                auto rth = subpass.color_attachments[i].rt_handle;
                // Imported external resource
                if (static_cast<int32_t>(rth) < 0) {
                    format = std::visit(RenderTargetTextureVariantVisitor{}, rs.texture_mapping.at(rth))
                                 ->GetTextureDescription()
                                 .format;
                } else {
                    format = static_cast<Rhi::ImageFormat>(rs.texture_creation_info.at(rth).t.format);
                }
                ret.color_attachment_format[i] = format;
            }
            auto drth = subpass.depth_attachment.rt_handle;
            if (static_cast<int32_t>(drth) < 0) {
                ret.depth_stencil_attachment_format =
                    std::visit(RenderTargetTextureVariantVisitor{}, rs.texture_mapping.at(drth))
                        ->GetTextureDescription()
                        .format;
            } else if (static_cast<int32_t>(drth) > 0) {
                ret.depth_stencil_attachment_format =
                    static_cast<Rhi::ImageFormat>(rs.texture_creation_info.at(drth).t.format);
            } else {
                ret.depth_stencil_attachment_format = Rhi::ImageFormat::UNDEFINED;
            }

            return ret;
        }
    };

    RenderGraphBuilder::RenderGraphBuilder(RenderSystem &system) : system(system), pimpl(std::make_unique<impl>()) {
        // Append a source pass.
        /* this->AddPass(
            RenderGraphPassBuilder{system}.SetName("Virtual Source").Get()
        ); */
    }
    RenderGraphBuilder::~RenderGraphBuilder() = default;

    RGTextureHandle RenderGraphBuilder::ImportExternalResource(
        RenderTargetTexture &texture, Rhi::MemoryAccessTypeImageBits prev_access
    ) {
        pimpl->rs.resource_counter++;
        auto ret = static_cast<RGTextureHandle>(-pimpl->rs.resource_counter);
        pimpl->rs.texture_mapping[ret] = &texture;

        if (prev_access != Rhi::MemoryAccessTypeImageBits::None) {
            // Inject a virtual pass if previous access is not None
            if (pimpl->passes.empty()) {
                this->AddPass(RenderGraphPassBuilder{system}.SetName("Virtual Source").Get());
            }
            pimpl->passes.front().image_access[ret] = prev_access;
        }
        return ret;
    }

    RGTextureHandle RenderGraphBuilder::ImportExternalResource(
        RRTTHandle texture, Rhi::MemoryAccessTypeImageBits prev_access
    ) {
        pimpl->rs.resource_counter++;
        auto ret = static_cast<RGTextureHandle>(-pimpl->rs.resource_counter);
        pimpl->rs.texture_mapping[ret] = texture;

        if (prev_access != Rhi::MemoryAccessTypeImageBits::None) {
            // Inject a virtual pass if previous access is not None
            if (pimpl->passes.empty()) {
                this->AddPass(RenderGraphPassBuilder{system}.SetName("Virtual Source").Get());
            }
            pimpl->passes.front().image_access[ret] = prev_access;
        }
        return ret;
    }

    RGBufferHandle RenderGraphBuilder::ImportExternalResource(
        const Rhi::DeviceBuffer &buffer, Rhi::MemoryAccessTypeBuffer prev_access
    ) {
        pimpl->rs.resource_counter++;
        auto ret = static_cast<RGBufferHandle>(-pimpl->rs.resource_counter);
        pimpl->rs.buffer_mapping[ret] = &buffer;

        if (prev_access != Rhi::MemoryAccessTypeBuffer{Rhi::MemoryAccessTypeBufferBits::None}) {
            // Inject a virtual pass if previous access is not None
            if (pimpl->passes.empty()) {
                this->AddPass(RenderGraphPassBuilder{system}.SetName("Virtual Source").Get());
            }
            pimpl->passes.front().buffer_access[ret] = prev_access;
        }
        return ret;
    }

    RGBufferHandle RenderGraphBuilder::RequestBuffer(
        Rhi::BufferType usage, size_t size, std::string_view name
    ) noexcept {
        pimpl->rs.resource_counter++;
        auto ret = static_cast<RGBufferHandle>(pimpl->rs.resource_counter);
        pimpl->rs.buffer_creation_info[ret] = {
            .usage = usage,
            .size = size,
            .name = std::string{name},
        };
        return ret;
    }

    RGTextureHandle RenderGraphBuilder::RequestRenderTargetTexture(
        RenderTargetTexture::RenderTargetTextureDesc texture_description,
        RenderTargetTexture::SamplerDesc sampler_description,
        std::string_view name
    ) noexcept {
        pimpl->rs.resource_counter++;
        auto ret = static_cast<RGTextureHandle>(pimpl->rs.resource_counter);
        pimpl->rs.texture_creation_info[ret] = {
            .name = std::string{name},
            .t = texture_description,
            .s = sampler_description,
            .scale_x = -1.0f,
            .scale_y = -1.0f
        };
        return ret;
    }

    RGTextureHandle RenderGraphBuilder::RequestResizableRenderTargetTexture(
        RenderTargetTexture::RenderTargetTextureDesc texture_description,
        RenderTargetTexture::SamplerDesc sampler_description,
        float scale_x,
        float scale_y,
        std::string_view name
    ) {
        pimpl->rs.resource_counter++;
        auto ret = static_cast<RGTextureHandle>(pimpl->rs.resource_counter);
        pimpl->rs.texture_creation_info[ret] = {
            .name = std::string{name},
            .t = texture_description,
            .s = sampler_description,
            .scale_x = scale_x,
            .scale_y = scale_y
        };
        return ret;
    }

    void RenderGraphBuilder::AddPass(RenderGraphPass &&pass) noexcept {
        pimpl->passes.push_back(std::move(pass));
    }

    std::unique_ptr<RenderGraph> RenderGraphBuilder::BuildRenderGraph() {
        auto usage = pimpl->AnalysisUsage();
        auto dg = pimpl->AnalysisDependency(usage);
        // Maps reordered pass indices to original pass indices.
        auto pass_order = dg.TopologicalSort();
        // Remaps original pass indices to reordered pass indices.
        auto reordered_pass_lut = pass_order;
        for (uint32_t i = 0; i < pass_order.size(); i++) {
            reordered_pass_lut[pass_order[i]] = i;
        }
        auto reordered_usage = usage;
        for (auto &[r, u] : reordered_usage.image_usages) {
            for (auto &ru : u) ru.first = reordered_pass_lut[ru.first];
        }
        for (auto &[r, u] : reordered_usage.buffer_usages) {
            for (auto &ru : u) ru.first = reordered_pass_lut[ru.first];
        }
        reordered_usage.SortByPassIndex();

#if defined(ENGINE_RHI_BACKEND_VULKAN)
        // Find cross-queue dependencies for textures.
        // These dependencies require semaphores to correctly synchronize.
        std::unordered_map<
            uint32_t,
            std::unordered_map<uint32_t, std::pair<vk::PipelineStageFlags2, vk::PipelineStageFlags2>>>
            cross_queue_dep; // < all pass indices are reordered.
        auto AnalysisCrossQueueDependency = [&, this](const auto &usages) {
            for (const auto &[r, u] : usages) {
                auto last_affinity = pimpl->passes[pass_order[u.front().first]].affinity;
                auto last_affinity_pass = u.front().first;
                auto rid = static_cast<int32_t>(r);
                for (const auto &usage : u) {
                    if (pimpl->passes[pass_order[usage.first]].affinity != last_affinity) {
                        SDL_LogInfo(
                            SDL_LOG_CATEGORY_RENDER,
                            "Found cross-queue dependency from pass %s to "
                            "%s incurred by resource %d",
                            pimpl->passes[pass_order[last_affinity_pass]].name.c_str(),
                            pimpl->passes[pass_order[usage.first]].name.c_str(),
                            rid
                        );
                        auto new_affinity = pimpl->passes[pass_order[usage.first]].affinity;

                        auto src{AffinityToPipelineStage(last_affinity)}, dst{AffinityToPipelineStage(new_affinity)};
                        cross_queue_dep[last_affinity_pass][usage.first] = std::make_pair(src, dst);

                        last_affinity = pimpl->passes[pass_order[usage.first]].affinity;
                    }
                    last_affinity_pass = usage.first;
                }
            }
        };
        AnalysisCrossQueueDependency(reordered_usage.image_usages);
        AnalysisCrossQueueDependency(reordered_usage.buffer_usages);
#endif // ENGINE_RHI_BACKEND_VULKAN

        /**
         * Merge passes that do not have cross-queue dependencies.
         *
         * Passes separated by a cross-queue dependency are kept in separate
         * merge groups so that they can eventually be submitted to different
         * VkQueue instances. Each merged group gets a `signal_stage` and
         * `wait_stage` computed from the affinity transitions (see
         * `AnalysisCrossQueueDependency` above).
         *
         * @note Currently RenderGraph::Execute serializes all merged groups
         * onto a single graphics command buffer. The signal_stage / wait_stage
         * fields on RenderGraphCompiledPass are computed but not yet consumed
         * for actual cross-queue semaphore submission. When async compute is
         * implemented, these fields will drive the VkSubmitInfo semaphore
         * parameters.
         */
        std::unordered_set<uint32_t> affected_passes{};
        std::vector<std::vector<uint32_t>> merged_passes{};
        std::unordered_map<uint32_t, uint32_t> merged_pass_lut{};

#if defined(ENGINE_RHI_BACKEND_VULKAN)
        for (const auto &[p1, v] : cross_queue_dep) {
            affected_passes.insert(p1);
            for (const auto &[p2, _] : v) {
                affected_passes.insert(p2);
            }
        }
#endif // ENGINE_RHI_BACKEND_VULKAN
        merged_passes.push_back({});
        for (size_t i = 0; i < pass_order.size(); i++) {
            if (affected_passes.contains(i)) {
                merged_passes.push_back({});
            }
            // XXX: merge passes that signal on None and wait on None
            merged_passes.back().push_back(i);
            merged_pass_lut[i] = merged_passes.size() - 1;
        }

#if defined(ENGINE_RHI_BACKEND_VULKAN)
        // Rescan merged passes to obtain stages
        std::vector<vk::PipelineStageFlags2> signal_stage{}, wait_stage{};
        signal_stage.resize(merged_passes.size());
        wait_stage.resize(merged_passes.size());
        for (size_t i = 0; i < merged_passes.size(); i++) {
            for (auto src_pass : merged_passes[i]) {
                for (const auto &cqd : cross_queue_dep[src_pass]) {
                    auto dst_pass = cqd.first;

                    signal_stage[merged_pass_lut[src_pass]] |= cqd.second.first;
                    wait_stage[merged_pass_lut[dst_pass]] |= cqd.second.second;
                }
            }
        }

#endif // ENGINE_RHI_BACKEND_VULKAN
        // Construct compiled passes
        std::vector<RenderGraphCompiledPass> p{};
        p.resize(merged_passes.size());
        for (size_t i = 0; i < p.size(); i++) {
#if defined(ENGINE_RHI_BACKEND_VULKAN)
            p[i].wait_stage = wait_stage[i];
            p[i].signal_stage = signal_stage[i];
#endif // ENGINE_RHI_BACKEND_VULKAN
            p[i].subpasses = {};
#if defined(ENGINE_RHI_BACKEND_VULKAN)
#ifndef NDEBUG
            SDL_LogDebug(
                SDL_LOG_CATEGORY_RENDER,
                "Pass %d: Wait %s, Signal %s",
                static_cast<int32_t>(i),
                vk::to_string(wait_stage[i]).c_str(),
                vk::to_string(signal_stage[i]).c_str()
            );
#endif
#endif // ENGINE_RHI_BACKEND_VULKAN
            for (auto subpass_id : merged_passes[i]) {
                RenderGraphCompiledPass::Subpass subpass;
                const auto &old_p = pimpl->passes[pass_order[subpass_id]];
                subpass.pass_work = old_p.pass_function;
#ifndef NDEBUG
                SDL_LogDebug(
                    SDL_LOG_CATEGORY_RENDER,
                    "Processing subpass \"%s\" (merged into pass %d)",
                    old_p.name.c_str(),
                    static_cast<int32_t>(i)
                );
#endif
#if defined(ENGINE_RHI_BACKEND_VULKAN)
                // Build barriers for textures.
                for (auto [r, a] : old_p.image_access) {
                    const auto &u = reordered_usage.image_usages[r];
                    auto itr = std::lower_bound(
                        u.begin(),
                        u.end(),
                        std::make_pair(subpass_id, Rhi::MemoryAccessTypeImageBits{}),
                        UsageCache::less_by_pass_index<Rhi::MemoryAccessTypeImageBits>
                    );

                    vk::AccessFlags2 src_access, dst_access;
                    vk::PipelineStageFlags2 src_stage, dst_stage;
                    vk::ImageLayout src_layout, dst_layout;

                    // If first use is the first pass...
                    if (itr == u.begin()) {
                        src_access = vk::AccessFlagBits2::eNone;
                        src_stage = vk::PipelineStageFlagBits2::eNone;
                        src_layout = vk::ImageLayout::eUndefined;
                    } else {
                        itr = itr - 1;
                        src_access = GetAccessFlags({itr->second});
                        src_stage = GuessPipelineStageFromAccess(
                            pimpl->passes[pass_order[itr->first]].actual_type, itr->second
                        );
                        src_layout = GetImageLayout({itr->second});
                        // Cover intervening readers and the write they observed.
                        for (auto prior = itr;
                             prior != u.begin() && !HasWriteAccess(Rhi::MemoryAccessTypeImage{prior->second});) {
                            --prior;
                            src_access |= GetAccessFlags({prior->second});
                            src_stage |= GuessPipelineStageFromAccess(
                                pimpl->passes[pass_order[prior->first]].actual_type, prior->second
                            );
                        }
                    }
                    dst_access = GetAccessFlags({a});
                    dst_stage = GuessPipelineStageFromAccess(old_p.actual_type, a);
                    dst_layout = GetImageLayout({a});
                    vk::ImageAspectFlags aspect{};
                    if (pimpl->rs.texture_creation_info.contains(r)) {
                        aspect = Rhi::GetVkAspect(
                            static_cast<Rhi::ImageFormat>(
                                static_cast<std::underlying_type_t<RenderTargetTexture::RTTFormat>>(
                                    pimpl->rs.texture_creation_info[r].t.format
                                )
                            )
                        );
                    } else {
                        assert(pimpl->rs.texture_mapping.contains(r));
                        aspect = Rhi::GetVkAspect(
                            std::visit(RenderTargetTextureVariantVisitor{}, pimpl->rs.texture_mapping.at(r))
                                ->GetTextureDescription()
                                .format
                        );
                    }
#ifndef NDEBUG
                    SDL_LogDebug(
                        SDL_LOG_CATEGORY_RENDER,

                        "  Inserting image barrier for resource %d: "
                        "subpass \"%s\" (%s, %s, %s) "
                        "-> subpass \"%s\" (%s, %s, %s)",
                        static_cast<int32_t>(r),
                        pimpl->passes[pass_order[itr->first]].name.c_str(),
                        vk::to_string(src_stage).c_str(),
                        vk::to_string(src_access).c_str(),
                        vk::to_string(src_layout).c_str(),
                        old_p.name.c_str(),
                        vk::to_string(dst_stage).c_str(),
                        vk::to_string(dst_access).c_str(),
                        vk::to_string(dst_layout).c_str()
                    );
#endif
                    subpass.image_barriers.push_back(
                        std::make_pair(
                            r,
                            vk::ImageMemoryBarrier2{
                                src_stage,
                                src_access,
                                dst_stage,
                                dst_access,
                                src_layout,
                                dst_layout,
                                // XXX: Need QFOT for exclusive sharing mode resources.
                                vk::QueueFamilyIgnored,
                                vk::QueueFamilyIgnored,
                                nullptr,
                                vk::ImageSubresourceRange{
                                    aspect, 0, vk::RemainingMipLevels, 0, vk::RemainingArrayLayers
                                }
                            }
                        )
                    );
                }

                // Build barrier for buffers
                for (auto [r, a] : old_p.buffer_access) {
                    const auto &u = reordered_usage.buffer_usages[r];
                    auto itr = std::lower_bound(
                        u.begin(),
                        u.end(),
                        std::make_pair(subpass_id, Rhi::MemoryAccessTypeBuffer{}),
                        UsageCache::less_by_pass_index<Rhi::MemoryAccessTypeBuffer>
                    );

                    vk::AccessFlags2 src_access, dst_access;
                    vk::PipelineStageFlags2 src_stage, dst_stage;

                    // If first use is the first pass...
                    if (itr == u.begin()) {
                        src_access = vk::AccessFlagBits2::eNone;
                        src_stage = vk::PipelineStageFlagBits2::eNone;
                    } else {
                        itr = itr - 1;
                        src_access = GetAccessFlags({itr->second});
                        src_stage = AffinityToPipelineStage(pimpl->passes[pass_order[itr->first]].actual_type);
                        // Cover intervening readers and the write they observed.
                        for (auto prior = itr;
                             prior != u.begin() && !HasWriteAccess(Rhi::MemoryAccessTypeBuffer{prior->second});) {
                            --prior;
                            src_access |= GetAccessFlags({prior->second});
                            src_stage |= AffinityToPipelineStage(pimpl->passes[pass_order[prior->first]].actual_type);
                        }
                    }
                    dst_access = GetAccessFlags({a});
                    dst_stage = AffinityToPipelineStage(old_p.actual_type);

#ifndef NDEBUG
                    SDL_LogDebug(
                        SDL_LOG_CATEGORY_RENDER,
                        "  Inserting buffer barrier for resource %d: "
                        "subpass \"%s\" (%s, %s) "
                        "-> subpass \"%s\" (%s, %s)",
                        static_cast<int32_t>(r),
                        pimpl->passes[pass_order[itr->first]].name.c_str(),
                        vk::to_string(src_stage).c_str(),
                        vk::to_string(src_access).c_str(),
                        old_p.name.c_str(),
                        vk::to_string(dst_stage).c_str(),
                        vk::to_string(dst_access).c_str()
                    );
#endif

                    subpass.buffer_barriers.push_back(
                        std::make_pair(
                            r,
                            vk::BufferMemoryBarrier2{
                                src_stage,
                                src_access,
                                dst_stage,
                                dst_access,
                                // XXX: Need QFOT for exclusive sharing mode resources.
                                vk::QueueFamilyIgnored,
                                vk::QueueFamilyIgnored,
                                nullptr,
                                0,
                                vk::WholeSize
                            }
                        )
                    );
                }

#endif // ENGINE_RHI_BACKEND_VULKAN
                // Prepare attachment information
                subpass.per_rendering_info = pimpl->GetPerRenderingInfo(old_p);
                p[i].subpasses.push_back(std::move(subpass));
            }
        }

        RenderGraph2ExtraInfo e{};
        // Pass summaries follow declaration order.
        for (const auto &pass : pimpl->passes) {
            RenderGraphPassSummary summary{};
            summary.name = pass.name;
            summary.image_accesses.assign(pass.image_access.begin(), pass.image_access.end());
            summary.buffer_accesses.assign(pass.buffer_access.begin(), pass.buffer_access.end());
            e.pass_summaries.push_back(std::move(summary));
        }
        e.buffer_mapping = std::move(pimpl->rs.buffer_mapping);
        e.texture_mapping = std::move(pimpl->rs.texture_mapping);
        e.transient_texture_storage = pimpl->rs.MaterializeRenderTargetTextures(system);
        for (const auto &[k, v] : e.transient_texture_storage) {
            assert(!e.texture_mapping.contains(k));

            switch (v.index()) {
            case 0:
                e.texture_mapping[k] = std::get<0>(v).get();
                break;
            case 1:
                e.texture_mapping[k] = std::get<1>(v);
            }
        }
        e.transient_buffer_storage = pimpl->rs.MaterializeRenderBuffers(system);
        for (const auto &[k, v] : e.transient_buffer_storage) {
            assert(!e.buffer_mapping.contains(k));
            e.buffer_mapping[k] = v.get();
        }
        for (const auto &[r, a] : reordered_usage.image_usages) {
            if (static_cast<int32_t>(r) > 0) continue;
            e.first_persistent_texture_access[r] = a.front().second;
            e.last_persistent_texture_access[r] = a.back().second;
        }
        // Presentation uses the final access in compiled order.
        for (const auto &[r, a] : reordered_usage.image_usages) {
            if (a.empty()) continue;
            e.last_texture_access[r] = a.back().second;
        }
        return std::make_unique<RenderGraph>(std::move(p), std::move(e));
    }

} // namespace Engine
