#include "Render/UserInterface/GUISystem.h"

#include "Render/Backend/Vulkan/AttachmentUtilsFunc.h"
#include "Render/Pipeline/CommandBuffer.h"
#include "Render/RenderSystem.h"

#if defined(ENGINE_RHI_BACKEND_VULKAN)
#include "Render/RenderSystem/IPresentProvider.h"
#include "Rhi/Backend/Vulkan/VulkanHandles.h"
#include "Rhi/Backend/Vulkan/VulkanImageUtils.h"
#include "Rhi/Backend/Vulkan/VulkanStructs.h"
#include "Rhi/Device/DeviceInterface.h"
#include <SDL3/SDL.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_vulkan.h>
#include <iostream>
#include <vulkan/vulkan.hpp>

namespace Engine {

    struct GUISystem::impl {
        ImGuiContext *m_context{nullptr};

        struct VulkanResources {
            static constexpr std::array<vk::DescriptorPoolSize, 11> DESCRIPTOR_POOL_SIZES{
                vk::DescriptorPoolSize{vk::DescriptorType::eSampler, 1000},
                vk::DescriptorPoolSize{vk::DescriptorType::eCombinedImageSampler, 1000},
                vk::DescriptorPoolSize{vk::DescriptorType::eSampledImage, 1000},
                vk::DescriptorPoolSize{vk::DescriptorType::eStorageImage, 1000},
                vk::DescriptorPoolSize{vk::DescriptorType::eUniformTexelBuffer, 1000},
                vk::DescriptorPoolSize{vk::DescriptorType::eStorageTexelBuffer, 1000},
                vk::DescriptorPoolSize{vk::DescriptorType::eUniformBuffer, 1000},
                vk::DescriptorPoolSize{vk::DescriptorType::eStorageBuffer, 1000},
                vk::DescriptorPoolSize{vk::DescriptorType::eUniformBufferDynamic, 1000},
                vk::DescriptorPoolSize{vk::DescriptorType::eStorageBufferDynamic, 1000},
                vk::DescriptorPoolSize{vk::DescriptorType::eInputAttachment, 1000}
            };
            vk::UniqueDescriptorPool descriptor_pool{};
        } vkr{};

        void CleanUp() {
            if (m_context != nullptr) {
                ImGui_ImplSDL3_Shutdown();
                if (ImGui::GetIO().BackendRendererUserData) {
                    ImGui_ImplVulkan_Shutdown();
                }
                ImGui::DestroyContext(m_context);
            }
            m_context = nullptr;
            // This might not be necessary.
            vkr.descriptor_pool.reset(nullptr);
        }
    };

    GUISystem::GUISystem() : pimpl(std::make_unique<impl>()) {
    }

    GUISystem::~GUISystem() {
        Shutdown();
    }

    void GUISystem::Shutdown() noexcept {
        if (pimpl) pimpl->CleanUp();
        pimpl.reset();
    }

    bool GUISystem::WantCaptureMouse() const {
        return ImGui::GetIO().WantCaptureMouse;
    }

    bool GUISystem::WantCaptureKeyboard() const {
        return ImGui::GetIO().WantCaptureKeyboard;
    }

    void GUISystem::ProcessEvent(SDL_Event *event) const {
        ImGui_ImplSDL3_ProcessEvent(event);
    }

    void GUISystem::PrepareGUI() const {
        ImGui_ImplSDL3_NewFrame();
        ImGui_ImplVulkan_NewFrame();
        ImGui::NewFrame();
    }

    void GUISystem::DrawGUI(
        const AttachmentUtils::AttachmentDescription &att, Rhi::Extent2D extent, CommandBuffer &cb
    ) const {
        cb.BeginRendering(att, {}, extent, "GUI rendering pass");
        ImGui::Render();
        ImGui_ImplVulkan_RenderDrawData(
            ImGui::GetDrawData(), static_cast<VkCommandBuffer>(Rhi::ToVulkanCommandBuffer(cb.GetHandle())), nullptr
        );
        cb.EndRendering();
    }

    void GUISystem::DrawGUI(Rhi::CommandEncoder &encoder) const noexcept {
        ImGui::Render();
        ImGui_ImplVulkan_RenderDrawData(
            ImGui::GetDrawData(), static_cast<VkCommandBuffer>(Rhi::ToVulkanCommandBuffer(encoder.GetHandle())), nullptr
        );
    }

    void GUISystem::Create(SDL_Window *window) {
        SDL_LogInfo(0, "Initializing GUI system with ImGui.");
        assert(pimpl->m_context == nullptr && "Re-creating GUI system.");
        pimpl->m_context = ImGui::CreateContext();
        assert(pimpl->m_context && "Failed to create ImGui context.");
        ImGui_ImplSDL3_InitForVulkan(window);
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    }

    void GUISystem::CreateBackend(RenderSystem &render_system, Rhi::ImageFormat color_format, uint8_t samples) {
        const vk::Format color_attachment_format = Rhi::GetVkFormat(color_format);

        if (pimpl->vkr.descriptor_pool) {
            SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Recreating Vulkan backend for GUI subsystem.");
        } else {
            // The one descriptor pool the engine still creates outside the
            // descriptor arena. It is not a pool for engine bindings: the GUI
            // library allocates and frees those sets itself, the engine never
            // acquires one of them from the arena, and the arena cannot key or
            // reclaim them.
            vk::DescriptorPoolCreateInfo dpci{
                vk::DescriptorPoolCreateFlagBits::eFreeDescriptorSet, 1000, pimpl->vkr.DESCRIPTOR_POOL_SIZES
            };
            pimpl->vkr.descriptor_pool =
                ToVulkanDevice(render_system.GetDeviceInterface().GetDevice()).createDescriptorPoolUnique(dpci);
        }

        const auto &present_provider = render_system.GetPresentProvider();
        ImGui_ImplVulkan_InitInfo info{};
        info.Instance = ToVulkanInstance(render_system.GetDeviceInterface().GetInstance());
        info.PhysicalDevice = ToVulkanPhysicalDevice(render_system.GetDeviceInterface().GetPhysicalDevice());
        info.Device = ToVulkanDevice(render_system.GetDeviceInterface().GetDevice());
        info.Queue = render_system.GetDeviceInterface().GetQueueInfo().graphicsQueue;
        info.DescriptorPool = pimpl->vkr.descriptor_pool.get();
        info.ImageCount = present_provider.GetImageCount();
        info.MinImageCount = info.ImageCount;
        info.UseDynamicRendering = true;

        const vk::Format present_format = Rhi::GetVkFormat(render_system.GetPresentProvider().GetColorFormat());
        std::array<vk::Format, 1> formats = {
            {color_attachment_format == vk::Format::eUndefined ? present_format : color_attachment_format}
        };
        VkPipelineRenderingCreateInfoKHR pipeline{static_cast<VkPipelineRenderingCreateInfoKHR>(
            vk::PipelineRenderingCreateInfo{0, formats, vk::Format::eUndefined, vk::Format::eUndefined}
        )};

        info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
        info.PipelineInfoMain.PipelineRenderingCreateInfo = pipeline;

        if (!ImGui_ImplVulkan_Init(&info)) {
            // This should not happen as ImGui_ImplVulkan_Init only returns true.
            SDL_LogCritical(0, "Failed to initialize Vulkan backend for ImGui.");
            SDL_ShowSimpleMessageBox(
                SDL_MESSAGEBOX_ERROR,
                "Critical Error",
                "Cannot initialize Vulkan backend for ImGUI.\n"
                "This is an unrecoverable error and the program will now terminate.",
                nullptr
            );
            std::terminate();
        }
    }
    ImGuiContext *GUISystem::GetCurrentContext() const {
        assert(pimpl->m_context);
        return pimpl->m_context;
    }
    void GUISystem::ResetColorAttachmentFormat(Rhi::ImageFormat format, uint8_t samples) noexcept {
        const vk::Format vk_format = Rhi::GetVkFormat(format);
        VkPipelineRenderingCreateInfoKHR prci{static_cast<VkPipelineRenderingCreateInfoKHR>(
            vk::PipelineRenderingCreateInfo{0, {vk_format}, vk::Format::eUndefined, vk::Format::eUndefined}
        )};
        ImGui_ImplVulkan_PipelineInfo pi{
            .RenderPass = nullptr,
            .Subpass = 0,
            .MSAASamples = VK_SAMPLE_COUNT_1_BIT,
            .PipelineRenderingCreateInfo = prci,
            .SwapChainImageUsage = 0
        };
        ImGui_ImplVulkan_CreateMainPipeline(&pi);
    }

    ImTextureID GUISystem::AddTexture(const Rhi::Texture &texture) {
        // This backend registers a descriptor set per image: the view and sampler the texture owns
        // are written into it, in the layout a sampled read expects.
        return reinterpret_cast<ImTextureID>(ImGui_ImplVulkan_AddTexture(
            Rhi::ToVulkanSampler(texture.GetSampler()),
            Rhi::ToVulkanImageView(texture.GetImageView()),
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
        ));
    }

    void GUISystem::RemoveTexture(ImTextureID texture_id) {
        if (texture_id == ImTextureID_Invalid) {
            return;
        }
        ImGui_ImplVulkan_RemoveTexture(reinterpret_cast<VkDescriptorSet>(texture_id));
    }
} // namespace Engine

#endif
