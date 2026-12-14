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

    /**
     * @brief Main locator for the rendering system services.
     */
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
         * @brief Construct the render system (before Create()).
         *
         * @param parent_window  The SDL window; pass an empty/null weak_ptr for
         *                       headless operation without a window.
         * @param device_context The Rhi device context.
         * @param extent         Reference extent for the offscreen/present
         *                       target. If either component is 0, Create()
         *                       derives it: in windowed mode via
         *                       SDL_GetWindowSizeInPixels; in headless mode a 0
         *                       extent is invalid (no window to query), so
         *                       headless callers must pass a non-zero size
         *                       explicitly or Create() throws.
         */
        RenderSystem(
            std::weak_ptr<SDLWindow> parent_window, Rhi::DeviceContext &device_context, Rhi::Extent2D extent = {0, 0}
        );

        RenderSystem(const RenderSystem &) = delete;
        RenderSystem(RenderSystem &&) = delete;
        void operator=(const RenderSystem &) = delete;
        void operator=(RenderSystem &&) = delete;

        /**
         * @brief Create the render system and initialize all subsystems.
         *
         * @see Rhi::DeviceInterface
         * for details on how the Vulkan abstraction layer is initialized.
         */
        void Create();

        ~RenderSystem();

        /**
         * @brief Release renderer resources before the device is destroyed.
         */
        void Shutdown() noexcept;

        /// @brief Halt the execution of the current thread and wait for GPU to be idle.
        void WaitForIdle() const;

        /// @brief Update the swapchain in response of a window resize etc.
        /// @note You need to recreate depth images and framebuffers that refer to the swap chain.
        void UpdateSwapchain();

        /**
         * @brief Start the rendering of the next frame.
         *
         * This method also submits necessary data to GPU, meaning that all logic
         * that might change these data must finish before calling it.
         * If you start a frame by manually calling `FrameManager::StartFrame()`,
         * then you must make sure that these data are submitted correctly yourself.
         *
         * @todo buffer and texture submissions are completed by `FrameManager`.
         * Maybe we should unify these two data streams.
         */
        uint32_t StartFrame();

        /**
         * @brief Begin a frame only if its slot is free, and skip it otherwise.
         *
         * @return The image index to render to, `k_frame_busy` when the slot is still in flight, or
         *         `~0u` when the presentation target could not be acquired (out of date, minimized).
         *
         * A product frame path uses this rather than `StartFrame`: the slot is polled, so a frame
         * the GPU has not finished with is skipped and retried instead of blocking the thread that
         * would present it. The two skip values are distinct because only the out-of-date one may
         * recreate the presentation target; recreating it for a busy slot reconfigures a surface
         * that was fine - and on a canvas, clears what it was showing.
         */
        uint32_t TryStartFrame();

    private:
        /// @brief Fetch the frame's camera and light data and upload it into the frame slot.
        /// @note Both frame entry points do this; doing it in one place is what keeps a skipped
        /// frame from leaving the next one's uniforms one frame behind.
        void UploadFrameData();

    public:
        /**
         * @brief Complete the rendering of the current frame.
         *
         * Ends the main command buffer, records the copy command buffer via
         * `IPresentProvider::PrepareCopy`, submits ONE batch containing the
         * main render CB and the copy CB, then presents (see
         * `FrameManager::SubmitFrame`). This is the only time in a frame that
         * the swapchain image is written to.
         *
         * This method also does resource (i.e. swapchain) recreation if necessary.
         *
         * @param present_texture Final render target to present.
         * @param last_access Access mode of `present_texture` in its last pass
         *                    (used to derive the copy source barrier).
         */
        void CompleteFrame(const RenderTargetTexture &present_texture, Rhi::MemoryAccessTypeImageBits last_access);

        /**
         * @brief Get a handle to the Vulkan logical device that the current Render
         * System runs on.
         *
         */

        /**
         * @brief Get interfaces to all unique Vulkan low-level objects managed by the
         * system.
         */
        const Rhi::DeviceInterface &GetDeviceInterface() const;

        /// @brief Get the allocator service
        const Rhi::AllocatorState &GetAllocatorState() const;
        /// @brief Get the device-scoped GPU facilities (device, allocator, resource cache)
        Rhi::DeviceContext &GetDeviceContext();
        /// @brief Get the present provider (windowed or headless)
        IPresentProvider &GetPresentProvider();
        /// @brief Get the frame manager
        RenderSystemState::FrameManager &GetFrameManager();
        /// @brief Get the renderer manager
        RenderSystemState::RendererManager &GetRendererManager();
        /// @brief Get the immutable resource cache
        Rhi::ImmutableResourceCache &GetIRCache();
        /// @brief Get the camera manager
        RenderSystemState::CameraManager &GetCameraManager();
        /// @brief Get the manager for scene data (e.g lightings)
        RenderSystemState::SceneDataManager &GetSceneDataManager();
        /// @brief Get the manager for resizable render target textures
        RenderSystemState::ResizableRTTManager &GetResizableRTTManager();

        template <typename ResourceManagerType>
        ResourceManagerType *GetRenderResourceManager() {
            return std::get<ResourceManagerType *>(m_resource_managers);
        }
    };
} // namespace Engine

#pragma GCC diagnostic pop

#endif // RENDER_RENDERSYSTEM
