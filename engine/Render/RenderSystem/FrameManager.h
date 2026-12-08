#ifndef RENDER_RENDERSYSTEM_FRAMEMANAGER_INCLUDED
#define RENDER_RENDERSYSTEM_FRAMEMANAGER_INCLUDED

#include "Render/render_export.h"
#include "Rhi/Command/CommandEncoder.h"
#include "Rhi/Device/MemoryAccessTypes.h"

// May be safe to include here as this header is not included in other headers.

#include <functional>

namespace Engine {
    namespace Rhi {
        class DeviceBuffer;
        class SubmissionHelper;
    } // namespace Rhi
    class RenderSystem;
    class Texture;
    class CommandBuffer;
    class RenderTargetTexture;
    class IPresentProvider;

    /**
     * @brief Returned by `FrameManager::StartFrame` with a zero timeout when the frame slot is
     * still in use.
     *
     * Distinct from `~0u`, which means the presentation target could not be acquired (out of
     * date). The distinction matters: a busy slot must skip the frame and retry, while an
     * out-of-date target has to be recreated - and recreating it because a slot was busy
     * reconfigures a surface that was fine, which on a canvas also clears it.
     */
    inline constexpr uint32_t k_frame_busy = std::numeric_limits<uint32_t>::max() - 1u;

    namespace RenderSystemState {
        class FrameSemaphore;

        /// @brief Multiple frame in flight manager
        class RENDER_API FrameManager final {
        public:
            /**
             * @brief Expected frames-in-flight of the current application.
             *
             * Controls to what degree CPU codes can _overtake_ GPU codes. For
             * a default setting of 3, CPU can record commands 3 frames ahead
             * of the GPU. In general, higher value improves throughput but
             * makes latency larger.
             *
             * This number may be different from the swapchain image counts.
             */
            static constexpr uint32_t FRAMES_IN_FLIGHT = 3;

        private:
            struct impl;
            std::unique_ptr<impl> pimpl;

        public:
            FrameManager(RenderSystem &sys);
            ~FrameManager();

            /**
             * @brief Create the frame manager.
             *
             * Allocate synchronization primitives such as fences and semaphores.
             * Also allocates reused command buffers (i.e main command buffers).
             */
            void Create(IPresentProvider &present_provider);

            /**
             * @brief Rebuild the per-image present semaphores after the
             * presentation target was recreated.
             *
             * A swapchain image is re-acquired only after its previous present
             * operation completed, so one binary semaphore per image is safe to
             * reuse. When the image count changes (swapchain recreation), the
             * old semaphores must be replaced: the ones waited on by present
             * operations of the old swapchain must not be signaled again.
             *
             * @warning The device must be idle (no pending present operation on
             * the old swapchain); this is drained here for safety.
             */
            void OnPresentTargetRecreated();

            /// @brief Get the current frame-in-flight count.
            uint32_t GetFrameInFlight() const noexcept;
            /// @brief Get the current frame count.
            uint64_t GetTotalFrame() const noexcept;

            /**
             * @brief Wait for the most recently submitted frame to complete.
             *
             * Waits on the command-executed fence of the last frame submitted via
             * `SubmitFrame`. This is a precise wait (no full GPU drain) intended
             * for same-frame readback paths: fence-signaled implies the frame's
             * copy commands finished and its host-visible buffers are coherent.
             * The fence is captured at submit time, not via `GetFrameInFlight()`
             * (whose counter advances inside `CompleteFrame`).
             *
             * No-op when no frame has ever been submitted.
             */
            void WaitForFrameCompletion() const;

            /**
             * @brief Get the current free image index in the swapchain.
             *
             * @note This method is in general only used by render system
             * internally when presenting & interacting with the OS.
             * You might be looking for `GetFrameInFlight()`.
             */
            uint32_t GetFramebuffer() const noexcept;

            /**
             * @brief Begin recording the main command buffer of the current
             * frame in flight.
             *
             * The main command buffer lifecycle (begin/end/submit) belongs to
             * FrameManager: begin here, record render/physics commands, then
             * call `SubmitFrame()` which ends and submits it.
             *
             * @warning Must be called between `StartFrame()` and `SubmitFrame()`,
             * once each frame.
             */
            CommandBuffer BeginMainCommandBuffer();
            /// @brief The encoder over the current frame's main command buffer.
            Rhi::CommandEncoder &GetMainEncoder();

            /**
             * @brief Get the raw main command buffer handle of the current
             * frame in flight.
             */
            Rhi::CommandBufferHandle GetRawMainCommandBuffer();

            /**
             * @brief Start the rendering of a new frame.
             *
             * Wait for the
             * previous _copy_ command buffer of the same frame in flight counter to finish execution,
             *
             * reset corresponding command buffer and fence and acquire a new image on the swapchain that
             * is ready for rendering.
             *
             * @param timeout timeout in milliseconds
             *
             * @return The index of the available image on the swapchain,
             * which is used to determine
             * which framebuffer to render to.
             * @note The index of the available image might be different
             * from the counter of the current frame in flight.
             */
            uint32_t StartFrame(uint64_t timeout = std::numeric_limits<uint64_t>::max());

            /**
             * @brief Frame completion: the single per-frame submit + present.
             *
             * Ends the main command buffer, records the copy command buffer via
             * `IPresentProvider::PrepareCopy` (nullptr when headless), submits
             * ONE `vkQueueSubmit2` batch containing both the main render CB and
             * the copy CB (in-order execution, zero signals between them;
             * barriers handle layout), then presents waiting on the frame
             * completion credential.
             *
             * The batch unconditionally signals `timeline@4` + the
             * command-executed fence, so the frame sync chain closes even in
             * headless mode (no deadlock).
             *
             * @param present_texture Final render target to present.
             * @param last_access Access mode of `present_texture` in its last
             *                    pass (used to derive the copy source barrier).
             * @return True if the swapchain needs to be recreated.
             */
            [[nodiscard]]
            bool SubmitFrame(const RenderTargetTexture &present_texture, Rhi::MemoryAccessTypeImageBits last_access);

            /// @brief Get the submission helper.
            Rhi::SubmissionHelper &GetSubmissionHelper();

            /// @brief Get the current frame semaphore.
            const FrameSemaphore &GetFrameSemaphore() const noexcept;

            /**
             * @brief Function type of callback of readback operations.
             *
             * Data retrieved from the device is stored in the device buffer.
             * This buffer can be mapped to the host VM for reading.
             */
            /// @brief What runs when a read-back has landed.
            ///
            /// The buffer is *borrowed*: it belongs to the frame manager's pool and is returned to
            /// it once the callback returns, so it can be filled again instead of a fresh
            /// allocation being made every frame - which is what the test suite does.
            using ReadbackCallback = std::function<void(Rhi::DeviceBuffer &)>;
            /**
             * @brief Register a callback for buffer or texture readback.
             *
             * The callback is associated with the current frame-in-flight.
             * After all command buffers in the current frame-in-flight are
             * completed, a special command buffer containing copying commands
             * will be executed.
             *
             * On completion of subsequent frames, registered callbacks will be
             * executed if the copying is completed.
             * Typically a delay of one to two frames can be expected.
             *
             * This readback supports buffer only to avoid dealing with layout
             * transition problem. Issue a copy to buffer command in your
             * rendering loop to copy your texture to a buffer first.
             *
             * @return Whether the callback can be added to current frame-in-flight.
             * If too many readback requests are not fulfilled, the registering
             * might fail.
             */
            bool RegisterReadbackCallback(const Rhi::DeviceBuffer &buffer, ReadbackCallback cb);

            /**
             * @brief Declare that this frame's submission makes a buffer host-readable.
             *
             * The caller records the copy into the frame's own command buffer and calls
             * this once per buffer it copies into before `CompleteFrame`: the declaration
             * rides the frame-completion submission's `readbacks` list, so the buffer's
             * window opens with that submission's completion - the fence
             * `WaitForFrameCompletion` observes. Cleared when the frame is submitted; a
             * declaration on a frame that ends up skipped is dropped with it.
             */
            void DeclareFrameReadback(Rhi::DeviceBuffer &buffer);
        };
    } // namespace RenderSystemState
} // namespace Engine

#endif // RENDER_RENDERSYSTEM_FRAMEMANAGER_INCLUDED
