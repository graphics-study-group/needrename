#include "MaterialInstance.h"

#include "Render/Asset/Material/MaterialAsset.h"
#include "Render/Pipeline/Material/MaterialLibrary.h"
#include "Render/Pipeline/PipelineUtils.hpp"
#include "Render/Pipeline/Renderer/VertexAttribute.h"
#include "Render/RenderSystem.h"
#include "Render/RenderSystem/FrameManager.h"
#include "Render/Resource/MaterialLibraryManager.h"
#include "Rhi/Buffer/StructuredBufferPlacer.h"
#include "Rhi/Device/DeviceContext.h"
#include "Rhi/Device/DeviceInterface.h"
#include "Rhi/Pipeline/ShaderParameterLayout.h"
#include "Rhi/Pipeline/ShaderResourceBinding.h"
#include "Rhi/Submission/SubmissionHelper.h"
#include "Rhi/Texture/TextureSubresourceView.h"
#include <Render/Asset/Material/MaterialAsset.h>
#include <Render/Asset/Texture/Image2DTextureAsset.h>
#include <Render/Asset/Texture/ImageCubemapAsset.h>
#include <Render/Asset/Texture/SolidColorTextureAsset.h>
#include <Rhi/Buffer/IndexedBuffer.h>
#include <SDL3/SDL.h>
#include <bitset>
#include <format>
#include <gtc/type_ptr.hpp>

namespace Engine {

    struct MaterialInstance::impl {
        struct PassInfo {
            // As UBOs and descriptor sets are GPU stuff, they only require two copies
            // (i.e. one for the frame being drawn, another to be updated by CPU). However
            // directly using the frame-in-flight index saves a lot of headache so we will
            // directly use this index.
            static constexpr uint32_t BACK_BUFFERS = 3;

            std::unordered_map<uint32_t, std::string> ubo_name_lut{};
            std::unordered_map<uint32_t, std::unique_ptr<Rhi::IndexedBuffer>> ubos{};

            std::bitset<8> _is_ubo_dirty{};
        };

        std::unique_ptr<Rhi::ShaderResourceBinding> p_srb{};
        std::unique_ptr<Rhi::StructuredBuffer> p_buffer{};
        std::unordered_map<const MaterialTemplate *, PassInfo> m_pass_infos{};

        // A small buffer for uniform buffer staging to avoid random write to UBO.
        std::vector<std::byte> m_buffer{};

        std::unordered_map<
            std::string,
            std::variant<std::shared_ptr<const Rhi::Texture>, std::shared_ptr<const Rhi::DeviceBuffer>>>
            owned_resources;

        void SetUboDirtyFlags() noexcept {
            for (auto &[k, v] : m_pass_infos) {
                v._is_ubo_dirty.set();
            }
        }

        auto CreatePassInfo(RenderSystem &system, MaterialTemplate &tpl)
            -> std::unordered_map<const MaterialTemplate *, PassInfo>::iterator {
            assert(!m_pass_infos.contains(&tpl));

            using PassInfo = impl::PassInfo;
            // Allocate uniform buffers and per-material descriptor sets
            PassInfo pass{};
            const auto &splayout = tpl.GetReflectedShaderInfo();

            for (const auto &pinterface : splayout.interfaces) {
                if (auto pbuffer = dynamic_cast<const Rhi::SPInterfaceBuffer *>(pinterface.get())) {
                    if (pbuffer->type == Rhi::SPInterfaceBuffer::Type::UniformBuffer) {
                        auto psb = dynamic_cast<const Rhi::SPInterfaceStructuredBuffer *>(pbuffer);
                        if (!psb) {
                            SDL_LogWarn(
                                SDL_LOG_CATEGORY_RENDER,
                                "Uniform buffer named %s is not structured, and cannot be manipulated.",
                                pbuffer->name.c_str()
                            );
                            continue;
                        }

                        pass.ubos[pbuffer->layout_binding] = Rhi::IndexedBuffer::CreateUnique(
                            system.GetAllocatorState(),
                            {Rhi::BufferTypeBits::HostAccessibleUniform},
                            psb->buffer_placer->GetBlockSize(),
                            system.GetDeviceInterface().QueryLimit(
                                Rhi::DeviceInterface::PhysicalDeviceLimitInteger::UniformBufferOffsetAlignment
                            ),
                            PassInfo::BACK_BUFFERS,
                            std::format("Indexed UBO {} for Material", pbuffer->name)
                        );
                        pass.ubo_name_lut[pbuffer->layout_binding] = pbuffer->name;
                    }
                }
            }
            pass._is_ubo_dirty.set();

            m_pass_infos[&tpl] = std::move(pass);
            return m_pass_infos.find(&tpl);
        }
    };

    MaterialInstance::MaterialInstance(RenderSystem &system, RenderSystemState::MaterialLibraryHandle library) :
        m_system(system), m_library(library), pimpl(std::make_unique<impl>()) {
        pimpl->p_srb = std::make_unique<Rhi::ShaderResourceBinding>(m_system.GetDeviceContext().GetDescriptorArena());
        pimpl->p_buffer = std::make_unique<Rhi::StructuredBuffer>();
    }

    MaterialInstance::~MaterialInstance() {
    }

    void MaterialInstance::AssignScalarVariable(const std::string &name, std::variant<uint32_t, float> value) {
        this->pimpl->SetUboDirtyFlags();
        struct Visitor {
            impl *pimpl;
            const std::string &name;

            void operator()(uint32_t v) {
                pimpl->p_buffer->SetVariable<uint32_t>(name, v);
            };
            void operator()(float v) {
                pimpl->p_buffer->SetVariable<float>(name, v);
            };
        };

        std::visit(Visitor{pimpl.get(), name}, value);
    }

    void MaterialInstance::AssignVectorVariable(const std::string &name, std::variant<glm::vec4, glm::mat4> value) {
        this->pimpl->SetUboDirtyFlags();

        struct Visitor {
            impl *pimpl;
            const std::string &name;

            void operator()(const glm::vec4 &v) {
                pimpl->p_buffer->SetVariable<const float, 4>(
                    name, std::span<const float, 4>(glm::value_ptr(v), glm::value_ptr(v) + 4)
                );
            };
            void operator()(const glm::mat4 &v) {
                pimpl->p_buffer->SetVariable<const float, 16>(
                    name, std::span<const float, 16>(glm::value_ptr(v), glm::value_ptr(v) + 16)
                );
            };
        };
        std::visit(Visitor{pimpl.get(), name}, value);
    }

    void MaterialInstance::AssignTexture(const std::string &name, std::shared_ptr<Rhi::Texture> texture) {
        this->pimpl->owned_resources[name] = texture;
        this->pimpl->p_srb->BindTexture(name, *texture);
    }

    void MaterialInstance::AssignTexture(
        const std::string &name, std::shared_ptr<Rhi::Texture> texture, Rhi::TextureSubresourceRange range
    ) {
        this->pimpl->owned_resources[name] = texture;
        this->pimpl->p_srb->BindTexture(name, *texture, range);
    }

    void MaterialInstance::AssignBuffer(const std::string &name, std::shared_ptr<const Rhi::DeviceBuffer> buffer) {
        this->pimpl->owned_resources[name] = buffer;
        this->pimpl->p_srb->BindBuffer(name, *buffer);
    }

    Rhi::DescriptorSetBinding MaterialInstance::UpdateGPUInfo(MaterialTemplate &tpl, uint32_t backbuffer) {
        assert(backbuffer < impl::PassInfo::BACK_BUFFERS);

        Rhi::DescriptorSetBinding binding{};
        if (!tpl.HasMaterialData()) return binding;

        auto itr = pimpl->m_pass_infos.find(&tpl);
        if (itr == pimpl->m_pass_infos.end()) {
            SDL_LogVerbose(
                SDL_LOG_CATEGORY_RENDER,
                "Lazily allocating descriptor and UBOs for material template %p.",
                static_cast<const void *>(&tpl)
            );
            itr = pimpl->CreatePassInfo(m_system, tpl);
        }
        auto &pass_info = itr->second;

        // First prepare descriptor writes
        for (const auto &[k, v] : pass_info.ubos) {
#if defined(ENGINE_RHI_BACKEND_WEBGPU)
            // WebGPU material layouts use static offsets, so include the frame slice in the bind group.
            pimpl->p_srb->BindBuffer(pass_info.ubo_name_lut[k], *v, v->GetSliceOffset(backbuffer), v->GetSliceSize());
#else
            pimpl->p_srb->BindBuffer(pass_info.ubo_name_lut[k], *v, 0, v->GetSliceSize());
            binding.dynamic_offsets.push_back(v->GetSliceOffset(backbuffer));
#endif
        }

        // Re-acquired on every bind: a handle is never held across epochs.
        binding.set = pimpl->p_srb->GetDescriptorSet(
            2, tpl.GetDescriptorSetLayoutRef(), tpl.GetReflectedShaderInfo(), true, false
        );

        // Then do UBO buffer writes
        if (pass_info._is_ubo_dirty[backbuffer]) {
            const auto &splayout = tpl.GetReflectedShaderInfo();

            for (const auto &[k, v] : pass_info.ubos) {
                auto itr = splayout.interface_name_mapping.find(pass_info.ubo_name_lut[k]);
                assert(itr != splayout.interface_name_mapping.end());
                auto pbuf = dynamic_cast<const Rhi::SPInterfaceStructuredBuffer *>(itr->second);
                assert(pbuf && pbuf->type == Rhi::SPInterfaceBuffer::Type::UniformBuffer);

                splayout.PlaceBufferVariable(pimpl->m_buffer, *pbuf, *pimpl->p_buffer);

                std::memcpy(v->GetSlicePtr(backbuffer), this->pimpl->m_buffer.data(), this->pimpl->m_buffer.size());
                // Close the mapped window: the write is published to the device before
                // the frame that binds this slice is submitted.
                v->FlushSlice(backbuffer);
            }

            pass_info._is_ubo_dirty[backbuffer] = false;
        }

        return binding;
    }

    Rhi::DescriptorSetBinding MaterialInstance::UpdateGPUInfo(
        const std::string &tag, const PipelineRuntimeInfo &pri, uint32_t backbuffer
    ) {
        auto tpl = GetLibrary().FindMaterialTemplate(tag, pri);
        assert(tpl);
        return this->UpdateGPUInfo(*tpl, backbuffer);
    }

    void MaterialInstance::Instantiate(MaterialAsset &asset) {
        SDL_LogInfo(
            SDL_LOG_CATEGORY_RENDER,
            "DIAG material '%s': %zu properties",
            asset.m_name.c_str(),
            asset.m_properties.size()
        );
        for (const auto &prop : asset.m_properties) {
            auto p = prop.second;
            if (SDL_getenv("NEEDRENAME_DIAG_MATERIAL") != nullptr && p.m_type == MaterialProperty::Type::Texture) {
                auto diag_asset = std::any_cast<AssetRef>(p.m_value).as<Asset>();
                if (auto *diag_tex = dynamic_cast<Image2DTextureAsset *>(diag_asset)) {
                    SDL_LogInfo(
                        SDL_LOG_CATEGORY_RENDER,
                        "DIAG material '%s': %s = texture %dx%d",
                        asset.m_name.c_str(),
                        prop.first.c_str(),
                        diag_tex->m_width,
                        diag_tex->m_height
                    );
                } else {
                    SDL_LogInfo(
                        SDL_LOG_CATEGORY_RENDER,
                        "DIAG material '%s': %s = a non-Image2D texture asset",
                        asset.m_name.c_str(),
                        prop.first.c_str()
                    );
                }
            }
            switch (p.m_type) {
            case MaterialProperty::Type::UBO:
                break;
            case MaterialProperty::Type::SSBO:
                break;
            case MaterialProperty::Type::StorageImage:
                break;
            case MaterialProperty::Type::Texture: {
                auto t_asset = std::any_cast<AssetRef>(p.m_value).as<Asset>();
                auto texture_asset = dynamic_cast<Image2DTextureAsset *>(t_asset);
                if (texture_asset) {
                    // TODO: We should allocate texture from assets in a pool.
                    auto texture = std::shared_ptr<Rhi::ImageTexture>(
                        texture_asset->CreateImageTexture(this->m_system.GetDeviceContext())
                    );
                    AssignTexture(prop.first, texture);
                    m_system.GetFrameManager().GetSubmissionHelper().EnqueueTextureBufferSubmission(
                        *texture, std::span{texture_asset->GetPixelData(), texture_asset->GetPixelDataSize()}
                    );
                }
                auto solid_color_asset = dynamic_cast<SolidColorTextureAsset *>(t_asset);
                if (solid_color_asset) {
                    std::shared_ptr texture = Rhi::ImageTexture::CreateUnique(
                        this->m_system.GetDeviceContext(),
                        Rhi::ImageTexture::ImageTextureDesc{
                            .dimensions = 2,
                            .width = 4,
                            .height = 4,
                            .depth = 1,
                            .mipmap_levels = 1,
                            .array_layers = 1,
                            .format = Rhi::ImageTexture::ImageTextureDesc::ImageTextureFormat::R8G8B8A8UNorm,
                            .is_cube_map = false
                        },
                        Rhi::Texture::SamplerDesc{},
                        "Sampled Albedo"
                    );
                    AssignTexture(prop.first, texture);
                    m_system.GetFrameManager().GetSubmissionHelper().EnqueueTextureClear(
                        *texture,
                        {solid_color_asset->m_color.r,
                         solid_color_asset->m_color.g,
                         solid_color_asset->m_color.b,
                         solid_color_asset->m_color.a}
                    );
                }
                break;
            }
            case MaterialProperty::Type::CubeTexture: {
                auto texture_asset = std::any_cast<AssetRef>(p.m_value).as<ImageCubemapAsset>();
                auto texture = std::shared_ptr<Rhi::ImageTexture>(
                    texture_asset->CreateImageTexture(this->m_system.GetDeviceContext())
                );
                AssignTexture(prop.first, texture);
                m_system.GetFrameManager().GetSubmissionHelper().EnqueueTextureBufferSubmission(
                    *texture, std::span{texture_asset->GetPixelData(), texture_asset->GetPixelDataSize()}
                );
                break;
            }
            case MaterialProperty::Type::Simple:
                switch (p.m_ubo_type) {
                case MaterialProperty::InBlockVarType::Float:
                    AssignScalarVariable("Material::" + prop.first, std::any_cast<float>(p.m_value));
                    break;
                case MaterialProperty::InBlockVarType::Int:
                    AssignScalarVariable("Material::" + prop.first, std::any_cast<uint32_t>(p.m_value));
                    break;
                case MaterialProperty::InBlockVarType::Vec4:
                    AssignVectorVariable("Material::" + prop.first, std::any_cast<glm::vec4>(p.m_value));
                    break;
                case MaterialProperty::InBlockVarType::Mat4:
                    AssignVectorVariable("Material::" + prop.first, std::any_cast<glm::mat4>(p.m_value));
                    break;
                default:;
                }
                break;
            default:
                SDL_LogError(SDL_LOG_CATEGORY_RENDER, "Unidentified material property %s.", prop.first.c_str());
            }
        }
    }
    MaterialLibrary &MaterialInstance::GetLibrary() const {
        return *m_system.GetRenderResourceManager<RenderSystemState::MaterialLibraryManager>()->Resolve(m_library);
    }
} // namespace Engine
