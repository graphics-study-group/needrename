#include "Rhi/Submission/SubmissionHelper.h"
#include "Rhi/Backend/Vulkan/VulkanHandles.h"

#include "Rhi/Backend/Vulkan/VulkanDebugUtils.h"
#include "Rhi/Backend/Vulkan/VulkanImageUtils.h"
#include "Rhi/Backend/Vulkan/VulkanStructs.h"
#include "Rhi/Buffer/DeviceBuffer.h"
#include "Rhi/Device/AllocatorState.h"
#include "Rhi/Device/DeviceInterface.h"
#include "Rhi/Device/MemoryAllocation.h"
#include "Rhi/Submission/EpochTracker.h"
#include "Rhi/Texture/Texture.h"
#include <SDL3/SDL.h>
#include <stdexcept>
#include <string>
#include <system_error>

namespace {
    enum class TextureTransferType {
        TextureUploadBefore,
        TextureUploadAfter,
        TextureClearBefore,
        TextureClearAfter
    };

    std::pair<vk::PipelineStageFlags2, vk::AccessFlags2> GetScope1Image(TextureTransferType type) {
        using enum TextureTransferType;
        switch (type) {
        case TextureUploadBefore:
        case TextureClearBefore:
            return std::make_pair(vk::PipelineStageFlagBits2::eFragmentShader, vk::AccessFlagBits2::eShaderRead);
        case TextureUploadAfter:
        case TextureClearAfter:
            return std::make_pair(vk::PipelineStageFlagBits2::eTransfer, vk::AccessFlagBits2::eTransferWrite);
        }
#if defined(_MSC_VER)
        __assume(false);
#else
        __builtin_unreachable();
#endif
    }
    std::pair<vk::PipelineStageFlags2, vk::AccessFlags2> GetScope2Image(TextureTransferType type) {
        using enum TextureTransferType;
        switch (type) {
        case TextureUploadBefore:
        case TextureClearBefore:
            return std::make_pair(vk::PipelineStageFlagBits2::eTransfer, vk::AccessFlagBits2::eTransferWrite);
        case TextureUploadAfter:
        case TextureClearAfter:
            return std::make_pair(vk::PipelineStageFlagBits2::eFragmentShader, vk::AccessFlagBits2::eShaderRead);
        }
#if defined(_MSC_VER)
        __assume(false);
#else
        __builtin_unreachable();
#endif
    }
    std::pair<vk::ImageLayout, vk::ImageLayout> GetLayouts(TextureTransferType type) {
        using enum TextureTransferType;
        switch (type) {
        case TextureUploadBefore:
        case TextureClearBefore:
            return std::make_pair(vk::ImageLayout::eUndefined, vk::ImageLayout::eTransferDstOptimal);
        case TextureUploadAfter:
        case TextureClearAfter:
            return std::make_pair(vk::ImageLayout::eTransferDstOptimal, vk::ImageLayout::eReadOnlyOptimal);
        }
#if defined(_MSC_VER)
        __assume(false);
#else
        __builtin_unreachable();
#endif
    }

    vk::ImageMemoryBarrier2 GetTextureBarrier(TextureTransferType type, vk::Image image, vk::ImageAspectFlags aspect) {
        auto [scope1, scope2, layouts] = std::tuple{GetScope1Image(type), GetScope2Image(type), GetLayouts(type)};
        vk::ImageSubresourceRange subresource{aspect, 0, vk::RemainingMipLevels, 0, vk::RemainingArrayLayers};
        vk::ImageMemoryBarrier2 barrier{
            scope1.first,
            scope1.second,
            scope2.first,
            scope2.second,
            layouts.first,
            layouts.second,
            vk::QueueFamilyIgnored,
            vk::QueueFamilyIgnored,
            image,
            subresource
        };
        return barrier;
    }

    enum class BufferTransferType {
        // Barrier before writing to a vertex buffer.
        VertexBefore,
        // Barrier after writing to a vertex buffer.
        VertexAfter,
        // General transfer to a unknown buffer
        GeneralTransferBefore,
        // General transfer to a unknown buffer
        GeneralTransferAfter
    };

    std::pair<vk::PipelineStageFlagBits2, vk::AccessFlags2> GetScope1Buffer(BufferTransferType type) {
        switch (type) {
        case BufferTransferType::VertexBefore:
            return std::make_pair(
                vk::PipelineStageFlagBits2::eVertexInput,
                vk::AccessFlagBits2::eVertexAttributeRead | vk::AccessFlagBits2::eIndexRead
            );
        case BufferTransferType::VertexAfter:
            return std::make_pair(vk::PipelineStageFlagBits2::eTransfer, vk::AccessFlagBits2::eTransferWrite);
        case BufferTransferType::GeneralTransferBefore:
            return std::make_pair(
                vk::PipelineStageFlagBits2::eAllCommands,
                vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite
            );
        case BufferTransferType::GeneralTransferAfter:
            return std::make_pair(vk::PipelineStageFlagBits2::eCopy, vk::AccessFlagBits2::eTransferWrite);
        default:
            assert(false && "Unexpected buffer transfer type.");
            return std::make_pair(vk::PipelineStageFlagBits2::eNone, vk::AccessFlagBits2::eNone);
        }
    }
    std::pair<vk::PipelineStageFlagBits2, vk::AccessFlags2> GetScope2Buffer(BufferTransferType type) {
        switch (type) {
        case BufferTransferType::VertexBefore:
            return std::make_pair(vk::PipelineStageFlagBits2::eTransfer, vk::AccessFlagBits2::eTransferWrite);
        case BufferTransferType::VertexAfter:
            return std::make_pair(
                vk::PipelineStageFlagBits2::eVertexInput,
                vk::AccessFlagBits2::eVertexAttributeRead | vk::AccessFlagBits2::eIndexRead
            );
        case BufferTransferType::GeneralTransferBefore:
            return std::make_pair(vk::PipelineStageFlagBits2::eCopy, vk::AccessFlagBits2::eTransferWrite);
        case BufferTransferType::GeneralTransferAfter:
            return std::make_pair(
                vk::PipelineStageFlagBits2::eAllCommands,
                vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite
            );
        default:
            assert(false && "Unexpected buffer transfer type.");
            return std::make_pair(vk::PipelineStageFlagBits2::eNone, vk::AccessFlagBits2::eNone);
        }
    }

    vk::MemoryBarrier2 GetBufferBarrier(BufferTransferType type) {
        return vk::MemoryBarrier2{
            GetScope1Buffer(type).first,
            GetScope1Buffer(type).second,
            GetScope2Buffer(type).first,
            GetScope2Buffer(type).second
        };
    }

    /**
     * @brief Wait for a fence to signal, reporting any failure as a thrown exception.
     *
     * vulkan-hpp checks the result inside `waitForFences` and throws for everything
     * except eSuccess and eTimeout, so comparing the returned result only ever observes
     * eTimeout - a lost device arrives as an exception instead. Both routes end up as
     * one message carrying `what`, so no failure is lost behind a dead comparison.
     */
    void WaitForFence(vk::Device device, vk::Fence fence, const char *what) {
        vk::Result wait_result{};
        try {
            wait_result = device.waitForFences({fence}, true, std::numeric_limits<uint64_t>::max());
        } catch (const std::system_error &error) {
            throw std::runtime_error(std::string(what) + ": " + error.what());
        }
        if (wait_result != vk::Result::eSuccess) {
            throw std::runtime_error(std::string(what) + ": " + vk::to_string(wait_result));
        }
    }

    /**
     * @brief Release a batch's staging through the retirement facility.
     *
     * Exact mode: the named epoch is the submission that carried this staging
     * and its fence has already been waited on, so the release condition holds
     * immediately and the allocations are freed in this cycle rather than being
     * parked for a full in-flight depth.
     */
    void ReleaseStaging(
        Engine::Rhi::EpochTracker &tracker,
        std::vector<std::unique_ptr<Engine::Rhi::BufferAllocation>> &staging,
        Engine::Rhi::EpochWatermark epoch
    ) noexcept {
        for (auto &allocation : staging) {
            if (!allocation) continue;
            tracker.RetireExact(std::move(*allocation), epoch);
        }
        staging.clear();
    }
} // namespace

namespace Engine::Rhi {
    enum class BatchState {
        Reset,
        Submitted
    };

    struct SubmissionHelper::impl {
        /// @brief One recorded operation, applied to a command buffer.
        using CmdOperation = std::function<void(vk::CommandBuffer)>;
        BatchState m_state{BatchState::Reset};

        std::queue<CmdOperation> m_pending_operations{};
        // Staging allocations of operations enqueued but not yet submitted.
        std::vector<std::unique_ptr<BufferAllocation>> m_pending_staging{};
        // Staging allocations of the deferred batch currently in flight, awaiting
        // reclamation by OnBatchComplete.
        std::vector<std::unique_ptr<BufferAllocation>> m_active_staging{};

        // The epoch this helper opened for the deferred batch currently in
        // flight. It is the only epoch this helper may report for that batch.
        EpochWatermark m_active_epoch{INVALID_EPOCH_WATERMARK};

        vk::UniqueCommandBuffer m_one_time_cb{};
        vk::UniqueFence m_completion_fence{};
    };

    SubmissionHelper::SubmissionHelper(
        const DeviceInterface &device_interface, const AllocatorState &allocator, EpochTracker &epoch_tracker
    ) :
        m_device_interface(device_interface), m_allocator(allocator), m_epoch_tracker(epoch_tracker),
        pimpl(std::make_unique<impl>()) {
        // Pre-allocate a fence
        vk::FenceCreateInfo fcinfo{};
        pimpl->m_completion_fence = ToVulkanDevice(m_device_interface.GetDevice()).createFenceUnique(fcinfo);
    }

    SubmissionHelper::~SubmissionHelper() {
        // A pending deferred batch must finish executing before its command
        // buffer and staging allocations are destroyed.
        if (pimpl->m_state != BatchState::Submitted) {
            return;
        }
        try {
            const vk::Result wait_result =
                ToVulkanDevice(m_device_interface.GetDevice())
                    .waitForFences({pimpl->m_completion_fence.get()}, true, std::numeric_limits<uint64_t>::max());
            if (wait_result != vk::Result::eSuccess) {
                SDL_LogWarn(
                    SDL_LOG_CATEGORY_RENDER,
                    "Pending submission had not signalled before teardown (%s); its staging stays parked.",
                    vk::to_string(wait_result).c_str()
                );
                return;
            }
        } catch (const std::exception &error) {
            SDL_LogError(
                SDL_LOG_CATEGORY_RENDER,
                "Waiting for the pending submission failed: %s. Its staging stays parked.",
                error.what()
            );
            return;
        }
        if (pimpl->m_active_epoch != INVALID_EPOCH_WATERMARK) {
            m_epoch_tracker.ReportComplete(pimpl->m_active_epoch);
            pimpl->m_active_epoch = INVALID_EPOCH_WATERMARK;
        }
    }

    void SubmissionHelper::EnqueueBufferSubmission(
        const DeviceBuffer &buffer, std::span<const std::byte> data, size_t buffer_offset
    ) {
        if (buffer_offset + data.size_bytes() > buffer.GetSize()) {
            throw std::invalid_argument("Too many bytes of data are submitted to the buffer.");
        }

        auto staging_buffer = std::make_unique<BufferAllocation>(
            m_allocator.AllocateBuffer({BufferTypeBits::StagingToDevice}, data.size_bytes(), "Staging buffer")
        );
        std::memcpy(staging_buffer->GetVMAddress(), data.data(), data.size_bytes());
        staging_buffer->FlushMemory();

        auto enqueued = [data, &buffer, pbuf = staging_buffer.get(), buffer_offset](vk::CommandBuffer cb) {
            auto mbarrier = GetBufferBarrier(BufferTransferType::GeneralTransferBefore);
            std::array<vk::BufferMemoryBarrier2, 1> barriers{};
            barriers[0] = {
                mbarrier.srcStageMask,
                mbarrier.srcAccessMask,
                mbarrier.dstStageMask,
                mbarrier.dstAccessMask,
                vk::QueueFamilyIgnored,
                vk::QueueFamilyIgnored,
                Rhi::ToVulkanBuffer(buffer.GetBuffer()),
                buffer_offset,
                data.size_bytes()
            };

            cb.pipelineBarrier2(vk::DependencyInfo{{}, {}, barriers, {}});
            vk::BufferCopy copy{0, buffer_offset, static_cast<vk::DeviceSize>(data.size_bytes())};
            cb.copyBuffer(ToVulkanBuffer(pbuf->GetBuffer()), Rhi::ToVulkanBuffer(buffer.GetBuffer()), {copy});

            mbarrier = GetBufferBarrier(BufferTransferType::GeneralTransferAfter);
            barriers[0] = {
                mbarrier.srcStageMask,
                mbarrier.srcAccessMask,
                mbarrier.dstStageMask,
                mbarrier.dstAccessMask,
                vk::QueueFamilyIgnored,
                vk::QueueFamilyIgnored,
                Rhi::ToVulkanBuffer(buffer.GetBuffer()),
                buffer_offset,
                data.size_bytes()
            };
            cb.pipelineBarrier2(vk::DependencyInfo{{}, {}, barriers, {}});
        };
        pimpl->m_pending_staging.push_back(std::move(staging_buffer));
        pimpl->m_pending_operations.push(enqueued);
    }

    void SubmissionHelper::EnqueueTextureBufferSubmission(const Texture &texture, std::span<const std::byte> data) {
        if (!(Rhi::GetVkAspect(texture.GetTextureDescription().format) & vk::ImageAspectFlagBits::eColor)) {
            throw std::invalid_argument("Selected texture does not contain color aspect.");
        }
        const size_t staging_size = texture.CalculateStagingBufferSizeNoMipmap();
        auto staging_buffer = std::make_unique<BufferAllocation>(
            m_allocator.AllocateBuffer({BufferTypeBits::StagingToDevice}, staging_size, "Staging buffer")
        );
        if (data.size_bytes() > staging_size) {
            throw std::invalid_argument("Too many data to be uploaded to texture.");
        }

        std::byte *mapped_ptr = staging_buffer->GetVMAddress();
        std::memcpy(mapped_ptr, data.data(), data.size_bytes());
        staging_buffer->FlushMemory();

        auto enqueued = [&texture, pbuf = staging_buffer.get()](vk::CommandBuffer cb) {
            // Transit layout to TransferDstOptimal
            std::array<vk::ImageMemoryBarrier2, 1> barriers = {GetTextureBarrier(
                TextureTransferType::TextureUploadBefore,
                ToVulkanImage(texture.GetImage()),
                Rhi::GetVkAspect(texture.GetTextureDescription().format)
            )};
            vk::DependencyInfo dinfo{vk::DependencyFlags{}, {}, {}, barriers};
            cb.pipelineBarrier2(dinfo);

            // Copy buffer to image
            vk::BufferImageCopy copy{
                0,
                0,
                0,
                vk::ImageSubresourceLayers{
                    Rhi::GetVkAspect(texture.GetTextureDescription().format),
                    0,
                    0,
                    texture.GetTextureDescription().array_layers
                },
                vk::Offset3D{0, 0, 0},
                vk::Extent3D{
                    texture.GetTextureDescription().width,
                    texture.GetTextureDescription().height,
                    texture.GetTextureDescription().depth
                }
            };
            cb.copyBufferToImage(
                ToVulkanBuffer(pbuf->GetBuffer()),
                ToVulkanImage(texture.GetImage()),
                vk::ImageLayout::eTransferDstOptimal,
                {copy}
            );

            // Transfer image for sampling
            barriers[0] = GetTextureBarrier(
                TextureTransferType::TextureUploadAfter,
                ToVulkanImage(texture.GetImage()),
                Rhi::GetVkAspect(texture.GetTextureDescription().format)
            );
            dinfo.setImageMemoryBarriers(barriers);
            cb.pipelineBarrier2(dinfo);
        };
        pimpl->m_pending_staging.push_back(std::move(staging_buffer));
        pimpl->m_pending_operations.push(enqueued);
    }

    void SubmissionHelper::EnqueueTextureClear(const Texture &texture, std::tuple<float, float, float, float> color) {
        if (!(Rhi::GetVkAspect(texture.GetTextureDescription().format) & vk::ImageAspectFlagBits::eColor)) {
            throw std::invalid_argument("Selected texture does not contain color aspect.");
        }

        auto enqueued = [&texture, color](vk::CommandBuffer cb) {
            // Transit layout to TransferDstOptimal
            std::array<vk::ImageMemoryBarrier2, 1> barriers = {GetTextureBarrier(
                TextureTransferType::TextureClearBefore,
                ToVulkanImage(texture.GetImage()),
                vk::ImageAspectFlagBits::eColor
            )};
            vk::DependencyInfo dinfo{vk::DependencyFlags{}, {}, {}, barriers};
            cb.pipelineBarrier2(dinfo);
            auto [r, g, b, a] = color;
            cb.clearColorImage(
                ToVulkanImage(texture.GetImage()),
                vk::ImageLayout::eTransferDstOptimal,
                vk::ClearColorValue{r, g, b, a},
                {vk::ImageSubresourceRange{
                    vk::ImageAspectFlagBits::eColor, 0, vk::RemainingMipLevels, 0, vk::RemainingArrayLayers
                }}
            );

            // Transfer image for sampling
            barriers[0] = GetTextureBarrier(
                TextureTransferType::TextureClearAfter,
                ToVulkanImage(texture.GetImage()),
                vk::ImageAspectFlagBits::eColor
            );
            dinfo.setImageMemoryBarriers(barriers);
            cb.pipelineBarrier2(dinfo);
        };
        pimpl->m_pending_operations.push(enqueued);
    }

    void SubmissionHelper::EnqueueTextureClear(const Texture &texture, float depth) {
        if (!(0.0f <= depth && depth <= 1.0f)) {
            SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Depth clear value %f is not in the range of [0.0, 1.0].", depth);
        }
        if (!(Rhi::GetVkAspect(texture.GetTextureDescription().format) & vk::ImageAspectFlagBits::eDepth)) {
            throw std::invalid_argument("Selected texture does not contain depth aspect.");
        }

        auto enqueued = [&texture, depth](vk::CommandBuffer cb) {
            // Transit layout to TransferDstOptimal
            std::array<vk::ImageMemoryBarrier2, 1> barriers = {GetTextureBarrier(
                TextureTransferType::TextureClearBefore,
                ToVulkanImage(texture.GetImage()),
                vk::ImageAspectFlagBits::eDepth
            )};
            vk::DependencyInfo dinfo{vk::DependencyFlags{}, {}, {}, barriers};
            cb.pipelineBarrier2(dinfo);
            cb.clearDepthStencilImage(
                ToVulkanImage(texture.GetImage()),
                vk::ImageLayout::eTransferDstOptimal,
                vk::ClearDepthStencilValue{depth, 0U},
                {vk::ImageSubresourceRange{
                    vk::ImageAspectFlagBits::eDepth, 0, vk::RemainingMipLevels, 0, vk::RemainingArrayLayers
                }}
            );

            // Transfer image for sampling
            barriers[0] = GetTextureBarrier(
                TextureTransferType::TextureClearAfter,
                ToVulkanImage(texture.GetImage()),
                vk::ImageAspectFlagBits::eDepth
            );
            dinfo.setImageMemoryBarriers(barriers);
            cb.pipelineBarrier2(dinfo);
        };
        pimpl->m_pending_operations.push(enqueued);
    }

    void SubmissionHelper::ExecuteSubmission(TimelineSignal signal) {
        if (pimpl->m_state != BatchState::Reset) {
            throw std::runtime_error(
                "ExecuteSubmission called while a previous batch is still pending. Call OnBatchComplete() first."
            );
        }

        auto device = ToVulkanDevice(m_device_interface.GetDevice());
        if (pimpl->m_pending_operations.empty()) {
            // We do not need to worry about synchronization too much
            // as timeline semaphores are guaranteed to be monotonically increasing.
            device.signalSemaphore(vk::SemaphoreSignalInfo{ToVulkanSemaphore(signal.semaphore), signal.value});
            return;
        }

        // Open this submission's own epoch before recording. It is the only
        // epoch this helper may report for the batch, and the epoch the batch's
        // staging is named against when it is released.
        const EpochWatermark epoch = m_epoch_tracker.BeginEpoch();

        // Allocate one-time command buffer
        const auto &queue_info = m_device_interface.GetQueueInfo();
        vk::CommandBufferAllocateInfo cbainfo{queue_info.graphicsPool.get(), vk::CommandBufferLevel::ePrimary, 1};
        auto cbs = device.allocateCommandBuffersUnique(cbainfo);
        assert(cbs.size() == 1);
        pimpl->m_one_time_cb = std::move(cbs[0]);
        DEBUG_SET_NAME_TEMPLATE(device, pimpl->m_one_time_cb.get(), "One-time submission CB");

        // Record all operations
        vk::CommandBufferBeginInfo cbbinfo{vk::CommandBufferUsageFlagBits::eOneTimeSubmit};
        pimpl->m_one_time_cb->begin(cbbinfo);
        DEBUG_CMD_START_LABEL(pimpl->m_one_time_cb.get(), "Resource Submission");

        while (!pimpl->m_pending_operations.empty()) {
            auto enqueued = pimpl->m_pending_operations.front();
            enqueued(pimpl->m_one_time_cb.get());
            pimpl->m_pending_operations.pop();
        }

        DEBUG_CMD_END_LABEL(pimpl->m_one_time_cb.get());
        pimpl->m_one_time_cb->end();

        // The batch's staging buffers must stay alive until the fence is
        // reaped by OnBatchComplete.
        pimpl->m_active_staging = std::move(pimpl->m_pending_staging);

        vk::SemaphoreSubmitInfo signal_submit{
            ToVulkanSemaphore(signal.semaphore), signal.value, vk::PipelineStageFlagBits2::eAllTransfer
        };
        vk::CommandBufferSubmitInfo cbsinfo{pimpl->m_one_time_cb.get()};
        // The batch is guaranteed to be sequential: either this is the first
        // submission, or the previous batch has been reaped (state == Reset).
        vk::SubmitInfo2 sinfo{vk::SubmitFlags{}, {}, {cbsinfo}, {signal_submit}};
        queue_info.graphicsQueue.submit2(sinfo, pimpl->m_completion_fence.get());

        pimpl->m_active_epoch = epoch;
        pimpl->m_state = BatchState::Submitted;
    }

    void SubmissionHelper::ExecuteSubmissionImmediately() {
        if (pimpl->m_state != BatchState::Reset) {
            throw std::runtime_error(
                "ExecuteSubmissionImmediately called while a delayed batch is still pending. Call OnBatchComplete() "
                "first."
            );
        }
        if (pimpl->m_pending_operations.empty()) return;

        // Open this submission's own epoch. Nothing has been submitted yet, so
        // no completion can be claimed; the epoch is reported below only once
        // the fence has actually been waited on.
        const EpochWatermark epoch = m_epoch_tracker.BeginEpoch();

        auto device = ToVulkanDevice(m_device_interface.GetDevice());
        vk::UniqueFence fence = device.createFenceUnique(vk::FenceCreateInfo{});

        const auto &queue_info = m_device_interface.GetQueueInfo();
        vk::CommandBufferAllocateInfo cbainfo{queue_info.graphicsPool.get(), vk::CommandBufferLevel::ePrimary, 1};
        auto cbs = device.allocateCommandBuffersUnique(cbainfo);
        assert(cbs.size() == 1);
        auto cb = std::move(cbs[0]);
        DEBUG_SET_NAME_TEMPLATE(device, cb.get(), "One-time submission CB");

        // Record all operations
        vk::CommandBufferBeginInfo cbbinfo{vk::CommandBufferUsageFlagBits::eOneTimeSubmit};
        cb->begin(cbbinfo);
        DEBUG_CMD_START_LABEL(cb.get(), "Resource Submission");

        while (!pimpl->m_pending_operations.empty()) {
            auto enqueued = pimpl->m_pending_operations.front();
            enqueued(cb.get());
            pimpl->m_pending_operations.pop();
        }

        DEBUG_CMD_END_LABEL(cb.get());
        cb->end();

        // Take only this batch's staging buffers; in-flight staging of the
        // deferred path (if any) is never touched here.
        auto this_batch_staging = std::move(pimpl->m_pending_staging);

        // Submit and wait for the fence.
        vk::CommandBufferSubmitInfo cbsinfo{cb.get()};
        vk::SubmitInfo2 sinfo{vk::SubmitFlags{}, {}, {cbsinfo}, {}};
        queue_info.graphicsQueue.submit2(sinfo, fence.get());
        WaitForFence(device, fence.get(), "Waiting for the immediate submission fence failed");

        // The submission is proven complete, so its epoch can be reported.
        // Reporting first is what lets the exact-mode release below free the
        // staging in this cycle instead of parking it.
        m_epoch_tracker.ReportComplete(epoch);
        ReleaseStaging(m_epoch_tracker, this_batch_staging, epoch);
    }

    void SubmissionHelper::OnBatchComplete() {
        if (pimpl->m_state == BatchState::Submitted) {
            auto device = ToVulkanDevice(m_device_interface.GetDevice());
            WaitForFence(device, pimpl->m_completion_fence.get(), "Waiting for the submission fence failed");

            device.resetFences({pimpl->m_completion_fence.get()});
            pimpl->m_one_time_cb.reset();

            // Only the epoch this helper opened for the upload submission may be
            // reported here: the upload's fence says nothing about the frame's
            // main batch, which is still in flight.
            const EpochWatermark epoch = pimpl->m_active_epoch;
            pimpl->m_active_epoch = INVALID_EPOCH_WATERMARK;
            pimpl->m_state = BatchState::Reset;

            m_epoch_tracker.ReportComplete(epoch);
            ReleaseStaging(m_epoch_tracker, pimpl->m_active_staging, epoch);
            return;
        }

        // Reset + unsubmitted operations: the frame ends while enqueued
        // uploads would never be submitted. All engine-internal Enqueues
        // happen before ExecuteSubmission in the frame loop; readback
        // callbacks must not perform uploads.
        if (!pimpl->m_pending_operations.empty()) {
            throw std::runtime_error(
                "OnBatchComplete called with unsubmitted operations. Enqueue operations must be submitted before "
                "the frame ends."
            );
        }
    }

} // namespace Engine::Rhi
