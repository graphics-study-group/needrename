#include "MaterialLibrary.h"

#include "Render/Asset/Material/MaterialTemplateAsset.h"
#include "Render/Pipeline/PipelineRuntimeInfo.h"
#include "Render/Pipeline/PipelineUtils.hpp"
#include "Rhi/Device/DeviceContext.h"
#include "Rhi/Pipeline/ShaderInterfaceDescription.h"
#include "Rhi/Pipeline/ShaderModule.h"
#include "Rhi/Pipeline/ShaderParameterLayout.h"
#include "Rhi/Resource/DescriptorArena.h"

#include <SDL3/SDL.h>
#include <cassert>
#include <format>
#include <string_view>
#include <unordered_set>

namespace Engine {
    struct MaterialLibrary::impl {
        struct PipelineAssetItem {
            AssetRef material_template_asset{};
        };

        struct PipelineBundle {
            /// Shader modules for the pipeline.
            std::vector<Rhi::ShaderModule> shader_modules{};
            /// Reflected pipeline info.
            Rhi::SPLayout reflected{};

            /// Descriptor set layout for material descriptors (could be null if no material descriptor is found).
            Rhi::DescriptorSetLayoutRef descriptor_set_layout{};
            /// Material pipeline layout.
            Rhi::PipelineLayoutHandle pipeline_layout{};

            std::unordered_map<
                PipelineRuntimeInfo,
                std::unique_ptr<MaterialTemplate>,
                PipelineUtils::pipeline_runtime_info_hasher>
                materials{};
        };

        std::unordered_map<std::string, PipelineBundle> pipeline_table{};
        std::unordered_map<std::string, PipelineAssetItem> pipeline_asset_table{};

        MaterialTemplate &GetPipelineOrCreate(
            RenderSystem &system, const std::string &tag, const PipelineRuntimeInfo &pri
        ) {
            auto itr = pipeline_table.find(tag);
            if (itr == pipeline_table.end() || !(itr->second.materials[pri])) {
                CreatePipeline(system, tag, pri);
            }
            return *pipeline_table[tag].materials[pri];
        }

        void CompileShaderModules(PipelineBundle &b, const RenderSystem &system, std::vector<AssetRef> &shader_refs) {
            b.reflected.interfaces.clear();
            b.reflected.interface_name_mapping.clear();

            b.shader_modules.clear();
            b.shader_modules.reserve(shader_refs.size());

            for (size_t i = 0; i < shader_refs.size(); i++) {
                assert(shader_refs[i].IsValid() && "Invalid shader asset.");

                auto shader_asset = shader_refs[i].as<ShaderAsset>();
                auto code = shader_asset->binary;
                // The baked description is preferred whenever the asset carries one: it is what a
                // build with no reflection library has, and reading it here on every backend keeps
                // the two paths the same one. Reflection remains the fallback for an asset that
                // predates the description.
                const std::optional<Engine::Rhi::ShaderInterfaceDescription> description =
                    shader_asset->interface_description.empty()
                        ? std::nullopt
                        : Engine::Rhi::ShaderInterfaceDescription::FromString(shader_asset->interface_description);
#if defined(ENGINE_RHI_HAS_REFLECTION)
                // This build can reflect, and reflection is what its pictures were validated
                // against, so it stays the path here. The description is used where reflection is
                // not linked - the browser - and the two are compared from there.
                b.reflected.Merge(Engine::Rhi::SPLayout::Reflect(code, true));
#else
                if (description.has_value()) {
                    // A shader may legitimately declare no binding at all - the debug
                    // write-through fragment does - and that is a description of zero bindings,
                    // not a missing one.
                    b.reflected.Merge(Engine::Rhi::SPLayout::FromDescription(description.value(), true));
                } else {
                    throw std::runtime_error(
                        "Shader asset '" + shader_asset->m_name
                        + "' has no interface description, and this build has no reflection library "
                          "to derive one from."
                    );
                }
#endif
#if defined(ENGINE_RHI_BACKEND_WEBGPU)
                // This backend's shader language is WGSL, which the bake wrote next to the
                // SPIR-V form. The reflection above still describes the same bindings: the
                // bake renumbers a combined sampler's sampler slot, and this backend expands
                // one combined binding into the two entries the shader declares.
                if (shader_asset->wgsl.empty()) {
                    throw std::runtime_error(
                        "Shader asset '" + shader_asset->m_name
                        + "' has no WGSL variant: a WebGPU "
                          "build stages its built-in shaders in baked form."
                    );
                }
                b.shader_modules.push_back(
                    Rhi::ShaderModule::Create(
                        system.GetDeviceInterface(),
                        std::as_bytes(std::span{shader_asset->wgsl.data(), shader_asset->wgsl.size()}),
                        std::format("Shader Module - {}", shader_asset->m_name)
                    )
                );
#else
                b.shader_modules.push_back(
                    Rhi::ShaderModule::Create(
                        system.GetDeviceInterface(),
                        std::as_bytes(std::span{code.data(), code.size()}),
                        std::format("Shader Module - {}", shader_asset->m_name)
                    )
                );
#endif
            }
        }

        /**
         * @brief Create general material pipeline layout,
         * which contains three descriptor sets, the last of which being reflected from shader.
         */
        void GenerateDescriptorSetAndPipelineLayout(
            PipelineBundle &b,
            RenderSystem &system,
            Rhi::DescriptorSetLayoutHandle scene_descriptors,
            Rhi::DescriptorSetLayoutHandle camera_descriptors,
            const std::string &name
        ) {
            auto desc_bindings = b.reflected.GenerateLayoutBindings(2, true, false);
            if (!desc_bindings.empty()) {
                unsigned ubo_count{0};
                for (auto &db : desc_bindings) {
                    if (db.type == Rhi::DescriptorType::UniformBuffer
                        || db.type == Rhi::DescriptorType::UniformBufferDynamic) {
                        ubo_count++;
                    }
                }
                if (ubo_count > 1) {
                    SDL_LogWarn(
                        SDL_LOG_CATEGORY_RENDER, "Found %u uniform buffer binding points instead of one.", ubo_count
                    );
                }

                // Resolved once, through the arena: this handle is what the
                // pipeline layout is built over and what every set for this
                // material is allocated against.
                b.descriptor_set_layout =
                    system.GetDeviceContext().GetDescriptorArena().ResolveLayout(desc_bindings, nullptr);

                const Rhi::PipelineLayoutDescription material_pipeline_description{
                    {scene_descriptors, camera_descriptors, b.descriptor_set_layout.handle},
                    {{0, RenderSystemState::RendererManager::GetPushConstantBlockSize(), false}}
                };
                b.pipeline_layout = system.GetIRCache().GetPipelineLayout(material_pipeline_description);
            } else {
                SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Material %s pipeline has no material descriptors.", name.c_str());

                const Rhi::PipelineLayoutDescription plain_pipeline_description{
                    {scene_descriptors, camera_descriptors},
                    {{0, RenderSystemState::RendererManager::GetPushConstantBlockSize(), false}}
                };
                b.pipeline_layout = system.GetIRCache().GetPipelineLayout(plain_pipeline_description);
            }
        }

        /**
         * @brief Create a pipeline, assuming that the asset corresponding to
         * both the tag and the runtime information.
         */
        void CreatePipeline(RenderSystem &system, const std::string &tag, const PipelineRuntimeInfo &pri) {
            auto itr = pipeline_asset_table.find(tag);
            assert(itr != pipeline_asset_table.end() && "Pipeline tag not found.");
            assert(itr->second.material_template_asset.IsValid() && "Invalid material template asset.");

            auto asset = itr->second.material_template_asset.as<MaterialTemplateAsset>();

            if (pipeline_table[tag].shader_modules.empty()) {
                CompileShaderModules(pipeline_table[tag], system, asset->properties.shaders.shaders);
                GenerateDescriptorSetAndPipelineLayout(
                    pipeline_table[tag],
                    system,
                    system.GetSceneDataManager().GetLightDescriptorSetLayout(),
                    system.GetCameraManager().GetDescriptorSetLayout(),
                    asset->name
                );
            }

            const auto &b = pipeline_table[tag];
            std::vector<Rhi::ShaderModuleHandle> shader_modules;
            std::transform(
                b.shader_modules.begin(),
                b.shader_modules.end(),
                std::back_inserter(shader_modules),
                [](const Rhi::ShaderModule &sm) { return sm.GetHandle(); }
            );
            pipeline_table[tag].materials[pri] = std::make_unique<MaterialTemplate>(
                system,
                asset->properties,
                shader_modules,
                b.pipeline_layout,
                b.descriptor_set_layout,
                b.reflected,
                pri,
                asset->name
            );

            SDL_LogInfo(
                SDL_LOG_CATEGORY_RENDER,
                "Created material %p.",
                static_cast<void *>(pipeline_table[tag].materials[pri].get())
            );
        }
    };

    MaterialLibrary::MaterialLibrary(RenderSystem &s) : m_system(s), pimpl(std::make_unique<impl>()) {
    }
    MaterialLibrary::~MaterialLibrary() {
    }
    const MaterialTemplate *MaterialLibrary::FindMaterialTemplate(
        const std::string &tag, const PipelineRuntimeInfo &pri
    ) const noexcept {
        auto itr = pimpl->pipeline_table.find(tag);
        if (itr != pimpl->pipeline_table.end() && itr->second.materials[pri]) {
            return itr->second.materials[pri].get();
        }
        if (itr == pimpl->pipeline_table.end()) {
            auto inserted = pimpl->pipeline_table.insert({tag, impl::PipelineBundle{}});
            assert(inserted.second && "Failed insertion into pipeline unordered map.");
            itr = inserted.first;
        }

        // The pipeline is not found -> try create from asset
        auto asset_itr = pimpl->pipeline_asset_table.find(tag);
        if (asset_itr == pimpl->pipeline_asset_table.end()) {
            // Existing custom libraries opt in to point depth draws with a separate vertex contract.
            if (tag != "PointShadowmap")
                SDL_LogError(SDL_LOG_CATEGORY_RENDER, "Cannot find pipeline tagged %s", tag.c_str());
            return nullptr;
        }

        return &pimpl->GetPipelineOrCreate(m_system, tag, pri);
    }

    MaterialTemplate *MaterialLibrary::FindMaterialTemplate(
        const std::string &tag, const PipelineRuntimeInfo &pri
    ) noexcept {
        return const_cast<MaterialTemplate *>(std::as_const(*this).FindMaterialTemplate(tag, pri));
    }

    MaterialTemplate &MaterialLibrary::ResolveFullscreen(
        const std::string &path, AssetRef asset, const PipelineRuntimeInfoPerRendering &rendering
    ) {
        auto [it, inserted] = pimpl->pipeline_asset_table.try_emplace(path, impl::PipelineAssetItem{std::move(asset)});
        auto *source = it->second.material_template_asset.as<MaterialTemplateAsset>();
        if (!source) throw std::invalid_argument("Template could not be loaded");
        const auto &colors = source->properties.attachments.color;
        auto count = std::find(
                         std::begin(rendering.color_attachment_format),
                         std::end(rendering.color_attachment_format),
                         Rhi::ImageFormat::UNDEFINED
                     )
                     - std::begin(rendering.color_attachment_format);
        if (colors.size() != count) throw std::invalid_argument("Color attachment count mismatch");
        for (size_t i = 0; i < colors.size(); ++i) {
            if (colors[i] != Rhi::ImageFormat::UNDEFINED && colors[i] != rendering.color_attachment_format[i])
                throw std::invalid_argument("Color attachment format mismatch");
        }
        auto &ds = source->properties.depth_stencil;
        if ((ds.depth_test_enable || ds.depth_write_enable)
            && !Rhi::HasDepthAspect(rendering.depth_stencil_attachment_format))
            throw std::invalid_argument("Expected depth attachment");
        if (ds.stencil_test_enable && !Rhi::HasStencilAspect(rendering.depth_stencil_attachment_format))
            throw std::invalid_argument("Expected stencil attachment");
        return pimpl->GetPipelineOrCreate(m_system, path, {{0}, rendering});
    }

    void MaterialLibrary::Instantiate(MaterialLibraryAsset &asset) {
        pimpl->pipeline_table.clear();
        for (auto &[tag, bundle] : asset.material_bundle) {
            pimpl->pipeline_asset_table[tag] =
                impl::PipelineAssetItem{.material_template_asset = bundle.material_template};
        }
    }
} // namespace Engine
