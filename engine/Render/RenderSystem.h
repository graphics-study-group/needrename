#ifndef RENDER_RENDERSYSTEM
#define RENDER_RENDERSYSTEM

#include "Render/render_export.h"
#include <glm.hpp>
#include <memory>
#include <tuple>

#include "Rhi/Device/MemoryAccessTypes.h"
#include "Rhi/RhiTypes.h"

// Suppress warning from std::enable_shared_from_this
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"

namespace vk {
    class Instance;
    class SurfaceKHR;
    class Device;
    class PhysicalDevice;
} // namespace vk

namespace Engine {
    namespace Rhi {
        class AllocatorState;
        class DeviceContext;
        class DeviceInterface;
        class ImmutableResourceCache;
    } // namespace Rhi
    class SDLWindow;
    class RendererComponent;
    class Camera;
    class CommandBuffer;
    class RenderTargetTexture;
    class IPresentProvider;

    namespace ConstantData {
        struct PerCameraStruct;
    };

    namespace RenderSystemState {
        class FrameManager;
        class RendererManager;
        class CameraManager;
        class SceneDataManager;
        class ResizableRTTManager;

        class MaterialInstanceManager;
        class MaterialLibraryManager;
        class StaticMeshResourceManager;
    }; // namespace RenderSystemState

    /** @brief Manages renderer services, frame recording and presentation. */
    class RENDER_API RenderSystem : public std::enable_shared_from_this<RenderSystem> {
    private:
        class impl;
        std::unique_ptr<impl> pimpl;

        std::tuple<
            RenderSystemState::MaterialInstanceManager *,
            RenderSystemState::MaterialLibraryManager *,
            RenderSystemState::StaticMeshResourceManager *>
            m_resource_managers{};

    public:
        /**
         * @brief Configure a windowed or headless renderer.
         *
         * Headless rendering requires a nonzero extent.
         * @param parent_window Window that outlives rendering, or nullptr for headless mode.
         * @param device_context RHI device context.
         * @param extent Target size in pixels. Zero selects the window size.
         */
        RenderSystem(SDLWindow *parent_window, Rhi::DeviceContext &device_context, Rhi::Extent2D extent = {0, 0});

        RenderSystem(const RenderSystem &) = delete;
        RenderSystem(RenderSystem &&) = delete;
        void operator=(const RenderSystem &) = delete;
        void operator=(RenderSystem &&) = delete;

        /** @brief Initialize rendering services and frame resources. */
        void Create();

        ~RenderSystem();

        /** @brief Release renderer resources before device teardown. */
        void Shutdown() noexcept;

        /** @brief Wait for GPU work to finish. */
        void WaitForIdle() const;

        /**
         * @brief Refresh the swapchain after a surface change.
         *
         * Recreate dependent depth images and framebuffers.
         */
        void UpdateSwapchain();

        /**
         * @brief Acquire a frame and upload scene data.
         *
         * @return The image index or ~0u if acquisition fails.
         */
        uint32_t StartFrame();

        /**
         * @brief Poll the frame slot and acquire an available image.
         *
         * @return The image index, k_frame_busy for an occupied slot, or ~0u on acquisition failure.
         */
        uint32_t TryStartFrame();

    private:
        void UploadFrameData();

    public:
        /**
         * @brief Submit the frame and present the final texture.
         *
         * @param present_texture Render target to present.
         * @param last_access Final texture access from RenderGraph::GetTextureLastAccess.
         */
        void CompleteFrame(const RenderTargetTexture &present_texture, Rhi::MemoryAccessTypeImageBits last_access);

        /** @brief Access the rendering device interface. */
        const Rhi::DeviceInterface &GetDeviceInterface() const;

        /** @brief Get the allocator service. */
        const Rhi::AllocatorState &GetAllocatorState() const;
        /** @brief Get the device-scoped GPU facilities (device, allocator, resource cache). */
        Rhi::DeviceContext &GetDeviceContext();
        /** @brief Get the present provider (windowed or headless). */
        IPresentProvider &GetPresentProvider();
        /** @brief Get the frame manager. */
        RenderSystemState::FrameManager &GetFrameManager();
        /** @brief Get the renderer manager. */
        RenderSystemState::RendererManager &GetRendererManager();
        /** @brief Get the immutable resource cache. */
        Rhi::ImmutableResourceCache &GetIRCache();
        /** @brief Get the camera manager. */
        RenderSystemState::CameraManager &GetCameraManager();
        /** @brief Access scene lighting and shared rendering data. */
        RenderSystemState::SceneDataManager &GetSceneDataManager();
        /** @brief Get the manager for resizable render target textures. */
        RenderSystemState::ResizableRTTManager &GetResizableRTTManager();

        /** @brief Access a render resource manager by type. */
        template <typename ResourceManagerType>
        ResourceManagerType *GetRenderResourceManager() {
            return std::get<ResourceManagerType *>(m_resource_managers);
        }
    };
} // namespace Engine

#pragma GCC diagnostic pop

#endif // RENDER_RENDERSYSTEM
