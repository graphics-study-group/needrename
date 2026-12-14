#include "RenderSystem.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <unordered_set>

#include "Render/Pipeline/CommandBuffer.h"
#include "Render/Pipeline/Renderer/Camera.h"
#include "Render/RenderSystem/CameraManager.h"
#include "Render/RenderSystem/FrameManager.h"
#include "Render/RenderSystem/IPresentProvider.h"
#include "Render/RenderSystem/RendererManager.h"
#include "Render/RenderSystem/ResizableRTTManager.h"
#if defined(ENGINE_RHI_BACKEND_VULKAN)
#include "Render/Backend/Vulkan/RenderSystem/OffscreenPresentProvider.h"
#include "Render/Backend/Vulkan/RenderSystem/SwapchainPresentProvider.h"
#else
#include "Render/Backend/WebGPU/RenderSystem/OffscreenPresentProvider.h"
#include "Render/Backend/WebGPU/RenderSystem/SurfacePresentProvider.h"
#endif
#include "Render/Resource/AllRenderResourceManagers.h"
#include "Rhi/Device/AllocatorState.h"
#include "Rhi/Device/DeviceContext.h"
#include "Rhi/Device/DeviceInterface.h"
#include "Rhi/Device/MemoryAccessTypes.h"
#include "Rhi/Submission/EpochTracker.h"

#include <Core/Functional/SDLWindow.h>

#include <iostream>
#include <stdexcept>
#if defined(ENGINE_RHI_BACKEND_VULKAN)
#include "Rhi/Backend/Vulkan/VulkanHandles.h"
#include "Rhi/Backend/Vulkan/VulkanStructs.h"
#include <vulkan/vulkan.hpp>
#endif

namespace Engine {
    struct RenderSystem::impl {
        impl(
            RenderSystem &parent,
            std::weak_ptr<SDLWindow> parent_window,
            Rhi::DeviceContext &device_context,
            Rhi::Extent2D extent
        ) :
            m_window(parent_window), m_device_context(device_context), m_extent(extent.width, extent.height),
            m_frame_manager(parent), m_renderer_manager(parent), m_scene_data_manager(parent), m_camera_manager(parent),
            m_resizable_rtt_manger(parent), m_material_instance_provider(parent), m_material_library_provider(parent),
            m_static_mesh_resource_provider(parent) {

            };

        std::weak_ptr<SDLWindow> m_window;

        Rhi::Extent2D m_extent{0, 0};

        Rhi::DeviceContext &m_device_context;

        std::unique_ptr<IPresentProvider> m_present_provider;
        RenderSystemState::FrameManager m_frame_manager;
        RenderSystemState::RendererManager m_renderer_manager;
        RenderSystemState::SceneDataManager m_scene_data_manager;
        RenderSystemState::CameraManager m_camera_manager;
        RenderSystemState::ResizableRTTManager m_resizable_rtt_manger;

        RenderSystemState::MaterialInstanceManager m_material_instance_provider;
        RenderSystemState::MaterialLibraryManager m_material_library_provider;
        RenderSystemState::StaticMeshResourceManager m_static_mesh_resource_provider;
    };

    RenderSystem::RenderSystem(
        std::weak_ptr<SDLWindow> parent_window, Rhi::DeviceContext &device_context, Rhi::Extent2D extent
    ) :
        pimpl(std::make_unique<RenderSystem::impl>(*this, parent_window, device_context, extent)),
        m_resource_managers{
            &pimpl->m_material_instance_provider,
            &pimpl->m_material_library_provider,
            &pimpl->m_static_mesh_resource_provider
        } {
    }

    void RenderSystem::Create() {
        bool is_headless = pimpl->m_window.expired();
        SDL_Window *sdl_window = is_headless ? nullptr : pimpl->m_window.lock()->GetWindow();

        Rhi::DeviceInterface &device_interface = pimpl->m_device_context.GetDeviceInterface();

        if (is_headless) {
            if (pimpl->m_extent.width == 0 || pimpl->m_extent.height == 0) {
                throw std::logic_error(
                    "RenderSystem: headless mode requires a non-zero extent (no window to derive one from)"
                );
            }
            pimpl->m_present_provider = std::make_unique<RenderSystemState::OffscreenPresentProvider>(
                device_interface,
                pimpl->m_device_context.GetAllocatorState(),
                pimpl->m_extent,
                Rhi::ImageFormat::R8G8B8A8UNorm,
                3
            );
            pimpl->m_resizable_rtt_manger.SetReferenceSize(pimpl->m_extent.width, pimpl->m_extent.height);
        } else {
            Rhi::Extent2D expected_extent = pimpl->m_extent;
            if (expected_extent.width == 0 || expected_extent.height == 0) {
                int w, h;
                SDL_GetWindowSizeInPixels(sdl_window, &w, &h);
                expected_extent.width = static_cast<uint32_t>(w);
                expected_extent.height = static_cast<uint32_t>(h);
            }

#if defined(ENGINE_RHI_BACKEND_VULKAN)
            auto spp = std::make_unique<RenderSystemState::SwapchainPresentProvider>();
            spp->Initialize(device_interface, expected_extent);
            pimpl->m_present_provider = std::move(spp);
#else
            // The surface comes from the window the engine already made: its HWND on desktop, the
            // shell's canvas on the web. Both are things a WebGPU surface can be built from.
            pimpl->m_present_provider = std::make_unique<RenderSystemState::SurfacePresentProvider>(
                device_interface, sdl_window, expected_extent
            );
#endif
            pimpl->m_resizable_rtt_manger.SetReferenceSize(expected_extent.width, expected_extent.height);
        }

        pimpl->m_frame_manager.Create(*pimpl->m_present_provider);
        pimpl->m_scene_data_manager.Create();
        pimpl->m_camera_manager.Create();
        SDL_LogInfo(SDL_LOG_CATEGORY_RENDER, "Vulkan initialization finished.");
    }

    void RenderSystem::Shutdown() noexcept {
        pimpl.reset();
    }

    RenderSystem::~RenderSystem() {
        // Resources are released by RAII.
        // SDL_LogInfo(SDL_LOG_CATEGORY_RENDER, "Destroying other resources by RAII.");
        std::cerr << "Render system deconstructed" << std::endl;
    }

    void RenderSystem::CompleteFrame(
        const RenderTargetTexture &present_texture, Rhi::MemoryAccessTypeImageBits last_access
    ) {
        if (pimpl->m_frame_manager.SubmitFrame(present_texture, last_access)) {
            this->UpdateSwapchain();
        }

        pimpl->m_material_instance_provider.TickFrame();
        pimpl->m_material_library_provider.TickFrame();
        pimpl->m_static_mesh_resource_provider.TickFrame();
    }

    const Rhi::DeviceInterface &RenderSystem::GetDeviceInterface() const {
        return pimpl->m_device_context.GetDeviceInterface();
    }

    const Rhi::AllocatorState &RenderSystem::GetAllocatorState() const {
        return pimpl->m_device_context.GetAllocatorState();
    }

    Rhi::DeviceContext &RenderSystem::GetDeviceContext() {
        return pimpl->m_device_context;
    }

    IPresentProvider &RenderSystem::GetPresentProvider() {
        return *pimpl->m_present_provider;
    }

    RenderSystemState::FrameManager &RenderSystem::GetFrameManager() {
        return pimpl->m_frame_manager;
    }

    RenderSystemState::RendererManager &RenderSystem::GetRendererManager() {
        return pimpl->m_renderer_manager;
    }

    Rhi::ImmutableResourceCache &RenderSystem::GetIRCache() {
        return pimpl->m_device_context.GetIRCache();
    }

    RenderSystemState::CameraManager &RenderSystem::GetCameraManager() {
        return pimpl->m_camera_manager;
    }

    RenderSystemState::SceneDataManager &RenderSystem::GetSceneDataManager() {
        return pimpl->m_scene_data_manager;
    }

    RenderSystemState::ResizableRTTManager &RenderSystem::GetResizableRTTManager() {
        return pimpl->m_resizable_rtt_manger;
    }

    void RenderSystem::WaitForIdle() const {
        // One device-idle broadcast for both ledgers: the retirement facility's
        // parked allocations and the descriptor arena's eligibility.
        pimpl->m_device_context.WaitForIdle();
    }

    void RenderSystem::UpdateSwapchain() {
        this->WaitForIdle();
        uint32_t width, height;
        int w, h;
        SDL_GetWindowSizeInPixels(pimpl->m_window.lock()->GetWindow(), &w, &h);
        if (w <= 0 || h <= 0) {
            // Minimized window (0x0 pixels): skip recreation and keep the last
            // valid reference size. The subsequent acquire fails and the
            // existing skip-frame path handles it; on restore this runs normally.
            SDL_LogDebug(SDL_LOG_CATEGORY_RENDER, "Skipping swapchain re-creation: zero window size.");
            return;
        }
        width = static_cast<uint32_t>(w);
        height = static_cast<uint32_t>(h);
        pimpl->m_present_provider->Recreate({width, height});
        // The old swapchain's present semaphores may still be in use by
        // presentation operations; replace them together with the images.
        pimpl->m_frame_manager.OnPresentTargetRecreated();
        pimpl->m_resizable_rtt_manger.SetReferenceSize(w, h);
    }

    uint32_t RenderSystem::StartFrame() {
        auto fb = pimpl->m_frame_manager.StartFrame();
        if (fb == std::numeric_limits<uint32_t>::max()) {
            // Swapchain out of date (e.g. window resize): recreate and retry once.
            SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Acquire returned out-of-date; recreating swapchain and retrying.");
            this->UpdateSwapchain();
            fb = pimpl->m_frame_manager.StartFrame();
        }
        if (fb == std::numeric_limits<uint32_t>::max()) {
            SDL_LogError(SDL_LOG_CATEGORY_RENDER, "Acquire still out-of-date after recreation; skipping frame.");
            return fb;
        }

        UploadFrameData();
        return fb;
    }

    uint32_t RenderSystem::TryStartFrame() {
        // A frame the engine may skip: the slot is polled, not waited for. A busy slot is
        // reported as `k_frame_busy` and the caller comes back next frame, which is what keeps a
        // product frame path free of the blocking wait `StartFrame` does.
        auto fb = pimpl->m_frame_manager.StartFrame(0);
        if (fb == k_frame_busy) {
            // The slot is still in flight. Nothing was acquired, so there is nothing to recreate;
            // recreating the presentation target here would reconfigure a surface that is fine,
            // and on a canvas that clears whatever it was showing.
            return fb;
        }
        if (fb == std::numeric_limits<uint32_t>::max()) {
            this->UpdateSwapchain();
            fb = pimpl->m_frame_manager.StartFrame(0);
        }
        if (fb == k_frame_busy || fb == std::numeric_limits<uint32_t>::max()) {
            return fb;
        }

        UploadFrameData();
        return fb;
    }

    void RenderSystem::UploadFrameData() {
        const uint32_t frame = GetFrameManager().GetFrameInFlight();
        GetCameraManager().FetchCameraData();
        GetCameraManager().UploadCameraData(frame);

        GetSceneDataManager().FetchLightData();
        GetSceneDataManager().UploadSceneData(frame);
    }

} // namespace Engine
