#include "ShadowCascadeResources.h"

#include <Render/Pipeline/CommandBuffer.h>
#include <Render/Pipeline/RenderGraph/RenderGraph.h>
#include <Render/Pipeline/RenderGraph/RenderGraphBuilder.h>
#include <Render/Pipeline/RenderGraph/RenderGraphPass.h>
#include <Render/RenderSystem.h>
#include <Render/RenderSystem/RendererManager.h>
#include <Render/RenderSystem/SceneDataManager.h>
#include <Render/Resource/RenderTargetTexture.h>

#include <algorithm>
#include <string>

namespace Engine {
    using RenderSystemState::RendererManager;
    using RenderSystemState::SceneDataManager;

    static std::vector<RGTextureHandle> ScheduleCascades(
        RenderGraphBuilder &builder,
        RenderSystem &system,
        RGBufferHandle model_matrices,
        bool add_passes,
        bool add_draws,
        std::vector<RGTextureHandle> shadow_ids
    ) {
        auto &scene_data = system.GetSceneDataManager();

        // The storage exists before this graph is built and its objects are never
        // replaced, so the graph imports every budgeted slot unconditionally. That
        // is what lets a light appear or disappear later without the graph being
        // rebuilt: the slots do not depend on the scene at all.

        shadow_ids.reserve(SceneDataManager::MAX_SHADOW_CASTING_LIGHTS);
        for (uint32_t slot = static_cast<uint32_t>(shadow_ids.size());
             slot < SceneDataManager::MAX_SHADOW_CASTING_LIGHTS;
             slot++) {
            shadow_ids.push_back(builder.ImportExternalResource(scene_data.GetShadowMapTexture(slot)));
        }

        const RendererManager::FilterCriteria shadow_caster_filter{
            RendererManager::FilterCriteria::BinaryCriterion::Yes
        };

        /**
         * Shadowmap passes — one per budgeted slot, each rendering all of its
         * light's cascades into their own array layer.
         */
        for (size_t light = 0; light < shadow_ids.size() && add_passes; light++) {
            auto pass_builder = RenderGraphPassBuilder{system}.SetName("Shadowmap Pass " + std::to_string(light));
            pass_builder.UseBuffer(
                model_matrices, Rhi::MemoryAccessTypeBuffer(Rhi::MemoryAccessTypeBufferBits::ShaderRandomRead)
            );
            builder.AddPass(
                pass_builder
                    .SetDepthStencilAttachment(
                        {shadow_ids[light],
                         {},
                         AttachmentUtils::LoadOperation::Clear,
                         AttachmentUtils::StoreOperation::Store,
                         AttachmentUtils::DepthClearValue{1.0f, 0U}}
                    )
                    .SetPassFunction([&system, light, shadow_caster_filter, add_draws, shadow_id = shadow_ids[light]](
                                         CommandBuffer &cb, const RenderGraph &rg
                                     ) {
                        const auto &scene_data = system.GetSceneDataManager();
                        // Every draw in this pass binds the scene set, and that set names the
                        // shadow maps. They are this pass's attachments, so the set is switched to
                        // the variant that names the fallback map for its duration - a pass may not
                        // list one of its own attachments as a resource.
                        SceneDataManager::ShadowPassScope shadow_pass_scope{scene_data};
                        auto *shadow_map_target = rg.GetInternalTextureResource(shadow_id);
                        const Rhi::Extent2D shadow_map_extent{
                            SceneDataManager::SHADOWMAP_SIZE, SceneDataManager::SHADOWMAP_SIZE
                        };
                        const Rhi::Rect2D shadow_map_scissor{{0, 0}, shadow_map_extent};

                        if (light >= scene_data.GetNumShadowCastingLights()) return;
                        // A light is still missing its cascades on the very first
                        // frame, or when its configuration could not be fitted.
                        const uint32_t cascade_count = std::min(
                            scene_data.GetLightCascadeCount(static_cast<uint32_t>(light)),
                            SceneDataManager::MAX_SHADOW_CASCADES
                        );
                        if (cascade_count == 0) {
                            // Nothing is drawn into the slot this frame, so the whole
                            // array texture is cleared: the slot must never keep
                            // contents from an earlier frame, whichever cascade the
                            // shading ends up reading.
                            //
                            // One layer at a time, because a render pass attachment is a
                            // single layer on every backend the seam targets: a view that
                            // spans the array is not an attachment, and asking for one is
                            // what a backend reports as "multiview required".
                            const auto &description = shadow_map_target->GetTextureDescription();
                            for (uint32_t layer = 0; layer < description.array_layers; layer++) {
                                cb.BeginRendering(
                                    {nullptr},
                                    {shadow_map_target,
                                     Rhi::TextureSubresourceRange{layer, 1, 0, 1},
                                     AttachmentUtils::LoadOperation::Clear,
                                     AttachmentUtils::StoreOperation::Store,
                                     AttachmentUtils::DepthClearValue{1.0f, 0U}},
                                    shadow_map_extent,
                                    "Shadowmap Pass"
                                );
                                cb.EndRendering();
                            }
                            return;
                        }

                        const RendererList renderers =
                            system.GetRendererManager().FilterAndSortRenderers(shadow_caster_filter);

                        for (uint32_t cascade = 0; cascade < cascade_count; cascade++) {
                            cb.BeginRendering(
                                {nullptr},
                                {shadow_map_target,
                                 Rhi::TextureSubresourceRange{cascade, 1, 0, 1},
                                 AttachmentUtils::LoadOperation::Clear,
                                 AttachmentUtils::StoreOperation::Store,
                                 AttachmentUtils::DepthClearValue{1.0f, 0U}},
                                shadow_map_extent,
                                "Shadowmap Pass"
                            );
                            cb.SetupViewport(
                                static_cast<float>(shadow_map_extent.width),
                                static_cast<float>(shadow_map_extent.height),
                                shadow_map_scissor
                            );
                            if (add_draws) {
                                cb.DrawRenderers(
                                    "Shadowmap",
                                    renderers,
                                    static_cast<int32_t>(light * SceneDataManager::MAX_SHADOW_CASCADES + cascade),
                                    shadow_map_extent
                                );
                            }
                            cb.EndRendering();
                        }
                    })
                    .Get()
                // NOTE: No WrapRenderPass() — the pass manages its cascade
                // renderings with explicit BeginRendering/EndRendering calls.
            );
        }

        return shadow_ids;
    }

    std::vector<RGTextureHandle> AddShadowCascadePasses(
        RenderGraphBuilder &builder, RenderSystem &system, RGBufferHandle matrices, bool passes, bool draws
    ) {
        return ScheduleCascades(builder, system, matrices, passes, draws, {});
    }

    std::vector<RGTextureHandle> AddSceneShadowPasses(
        RenderGraphBuilder &builder,
        RenderSystem &system,
        RGBufferHandle matrices,
        bool passes,
        bool draws,
        std::vector<RGTextureHandle> imports,
        bool points
    ) {
        if (!passes) return {};
        auto ids = ScheduleCascades(builder, system, matrices, true, draws, std::move(imports));
        if (!points) return ids;
        auto id = builder.ImportExternalResource(system.GetSceneDataManager().GetPointShadowMapTexture());
        ids.push_back(id);
        auto pass = RenderGraphPassBuilder{system}.SetName("Point Shadow");
        pass.UseBuffer(matrices, Rhi::MemoryAccessTypeBuffer(Rhi::MemoryAccessTypeBufferBits::ShaderRandomRead));
        pass.SetDepthStencilAttachment(
            {id,
             {},
             AttachmentUtils::LoadOperation::Clear,
             AttachmentUtils::StoreOperation::Store,
             AttachmentUtils::DepthClearValue{1.0f, 0U}}
        );
        pass.SetPassFunction([&system, id, draws](CommandBuffer &cb, const RenderGraph &rg) {
            const auto &data = system.GetSceneDataManager();
            const auto count = data.GetPointShadowCount();
            if (!count) return;
            SceneDataManager::ShadowPassScope scope{data};
            auto *target = rg.GetInternalTextureResource(id);
            constexpr Rhi::Extent2D extent{SceneDataManager::POINT_SHADOW_SIZE, SceneDataManager::POINT_SHADOW_SIZE};
            RendererList casters;
            if (draws)
                casters = system.GetRendererManager().FilterAndSortRenderers(
                    RendererManager::FilterCriteria{RendererManager::FilterCriteria::BinaryCriterion::Yes}
                );
            constexpr auto base = SceneDataManager::MAX_SHADOW_CASTING_LIGHTS * SceneDataManager::MAX_SHADOW_CASCADES;
            for (uint32_t layer = 0; layer < count * SceneDataManager::POINT_SHADOW_FACES; ++layer) {
                cb.BeginRendering(
                    {nullptr},
                    {target,
                     Rhi::TextureSubresourceRange{layer, 1, 0, 1},
                     AttachmentUtils::LoadOperation::Clear,
                     AttachmentUtils::StoreOperation::Store,
                     AttachmentUtils::DepthClearValue{1.0f, 0U}},
                    extent,
                    "Point Shadow"
                );
                if (draws) cb.DrawRenderers("PointShadowmap", casters, static_cast<int32_t>(base + layer), extent);
                cb.EndRendering();
            }
        });
        builder.AddPass(pass.Get());
        return ids;
    }
} // namespace Engine
