#include "Rhi/Device/AllocatorState.h"
#include "Rhi/Device/DeviceInterface.h"

#include "Rhi/Backend/Vulkan/VulkanStructs.h"
#include "Rhi/Buffer/DeviceBuffer.h"
#include "Rhi/Device/MemoryTypes.h"
#include "Rhi/Submission/EpochTracker.h"
#include "Rhi/Submission/SubmissionHelper.h"

#include <Rhi/Backend/Vulkan/VulkanHandles.h>
#include <SDL3/SDL.h>
#include <cstdint>
#include <functional>
#include <iostream>
#include <vector>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan.hpp>

using namespace Engine;
using namespace Engine::Rhi;

static bool g_pass = true;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl;                                        \
            g_pass = false;                                                                                            \
        }                                                                                                              \
    } while (0)

static bool ExpectRuntimeError(std::function<void()> fn) {
    try {
        fn();
    } catch (const std::runtime_error &) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

/// @brief Number of live VMA allocations, used to observe that staging was
/// actually freed rather than parked in the retirement facility.
static uint32_t LiveAllocationCount(Rhi::AllocatorState &allocator) {
    return static_cast<uint32_t>(allocator.GetLiveAllocationCount());
}

int main() {
    // Requires the SDL video subsystem for SDL_Vulkan_LoadLibrary(nullptr).
    SDL_Init(SDL_INIT_VIDEO);

    // Standalone headless facilities: no window, no RenderSystem, no FrameManager.
    Rhi::DeviceInterface::DeviceConfiguration cfg{
        .window = nullptr,
        .application_name = "Rhi::SubmissionHelper Standalone Test",
        .application_version = 0,
    };
    Rhi::DeviceInterface gpu_device{cfg};
    Rhi::AllocatorState allocator_state{gpu_device};
    // The retirement facility is standalone-constructible from the same
    // facilities the allocator is built from, and is installed through the
    // allocator's setter. Declared last so that it is destroyed first.
    Rhi::EpochTracker epoch_tracker{gpu_device.GetDevice()};
    allocator_state.SetRetireSink(&epoch_tracker);

    const auto device = Rhi::ToVulkanDevice(gpu_device.GetDevice());
    const auto &allocator = allocator_state;
    CHECK(device && "Rhi must create a Vulkan device headlessly.");

    // Initialize this module's copy of the dynamic dispatch loader (instance
    // first, then device). Same pattern as RenderSystem::Create.
    VULKAN_HPP_DEFAULT_DISPATCHER.init(Rhi::ToVulkanInstance(gpu_device.GetInstance()), ::vkGetInstanceProcAddr);
    VULKAN_HPP_DEFAULT_DISPATCHER.init(device);

    // Timeline semaphore for the caller-provided submission signal.
    vk::SemaphoreTypeCreateInfo stci{vk::SemaphoreType::eTimeline, 0};
    vk::SemaphoreCreateInfo sci{};
    sci.pNext = &stci;
    auto timeline = device.createSemaphoreUnique(sci);

    Rhi::SubmissionHelper helper{gpu_device, allocator_state, epoch_tracker};
    auto target = Rhi::DeviceBuffer::CreateUnique(allocator, {Rhi::BufferTypeBits::CopyTo}, 64, "Target buffer");
    std::vector<std::byte> data(64, std::byte{0xAB});

    // Case 1: empty-batch ExecuteSubmission advances the signal CPU-side;
    // idle OnBatchComplete is idempotent.
    helper.ExecuteSubmission(Rhi::TimelineSignal{Rhi::FromVulkan(timeline.get()), 1});
    uint64_t value = 0;
    CHECK(device.getSemaphoreCounterValue(timeline.get(), &value) == vk::Result::eSuccess && value == 1);
    helper.OnBatchComplete();

    // Case 2: normal submit -> reap -> re-submit cycle.
    helper.EnqueueBufferSubmission(*target, data);
    helper.ExecuteSubmission(Rhi::TimelineSignal{Rhi::FromVulkan(timeline.get()), 2});
    helper.OnBatchComplete();
    helper.EnqueueBufferSubmission(*target, data);
    helper.ExecuteSubmission(Rhi::TimelineSignal{Rhi::FromVulkan(timeline.get()), 3});
    helper.OnBatchComplete();

    // Case 3: consecutive deferred submissions are rejected.
    helper.EnqueueBufferSubmission(*target, data);
    helper.ExecuteSubmission(Rhi::TimelineSignal{Rhi::FromVulkan(timeline.get()), 4});
    CHECK(ExpectRuntimeError([&] {
        helper.ExecuteSubmission(Rhi::TimelineSignal{Rhi::FromVulkan(timeline.get()), 5});
    }));
    helper.OnBatchComplete();

    // Case 4: immediate submission while a deferred batch is pending is rejected.
    helper.EnqueueBufferSubmission(*target, data);
    helper.ExecuteSubmission(Rhi::TimelineSignal{Rhi::FromVulkan(timeline.get()), 6});
    CHECK(ExpectRuntimeError([&] { helper.ExecuteSubmissionImmediately(); }));
    helper.OnBatchComplete();

    // Case 5: frame end with unsubmitted operations is rejected; the state is
    // left untouched (Reset with pending operations), so submission recovers.
    helper.EnqueueBufferSubmission(*target, data);
    CHECK(ExpectRuntimeError([&] { helper.OnBatchComplete(); }));
    helper.ExecuteSubmission(Rhi::TimelineSignal{Rhi::FromVulkan(timeline.get()), 7});
    helper.OnBatchComplete();

    // Case 6: consecutive immediate submissions are legal (self-contained).
    helper.EnqueueBufferSubmission(*target, data);
    helper.ExecuteSubmissionImmediately();
    helper.EnqueueBufferSubmission(*target, data);
    helper.ExecuteSubmissionImmediately();

    // Case 7: mixing immediate and deferred submissions.
    helper.EnqueueBufferSubmission(*target, data);
    helper.ExecuteSubmission(Rhi::TimelineSignal{Rhi::FromVulkan(timeline.get()), 8});
    helper.OnBatchComplete();
    helper.EnqueueBufferSubmission(*target, data);
    helper.ExecuteSubmissionImmediately();

    // Case 8: destruction with a pending deferred batch does not crash
    // (the destructor waits on the batch fence).
    {
        Rhi::SubmissionHelper destructing_helper{gpu_device, allocator_state, epoch_tracker};
        auto destructing_target =
            Rhi::DeviceBuffer::CreateUnique(allocator, {Rhi::BufferTypeBits::CopyTo}, 64, "Destructing target");
        std::vector<std::byte> destructing_data(64, std::byte{0xCD});
        destructing_helper.EnqueueBufferSubmission(*destructing_target, destructing_data);
        destructing_helper.ExecuteSubmission(Rhi::TimelineSignal{Rhi::FromVulkan(timeline.get()), 9});
    }

    // Case 9: a partial upload with a non-zero offset writes exactly the
    // requested region and leaves the rest of the destination untouched.
    // Uses a host-mapped readback buffer so the result is verifiable on the
    // CPU without a separate download pass.
    {
        constexpr size_t kSize = 64;
        constexpr size_t kOffset = 32;
        constexpr size_t kChunk = 16;
        auto rb = Rhi::DeviceBuffer::CreateUnique(
            allocator, {Rhi::BufferTypeBits::ReadbackFromDevice}, kSize, "Partial upload readback"
        );
        std::byte *mapped = rb->GetVMAddress();
        for (size_t i = 0; i < kSize; ++i) mapped[i] = std::byte{0x01};
        rb->Flush();

        std::vector<std::byte> chunk(kChunk, std::byte{0x77});
        helper.EnqueueBufferSubmission(*rb, chunk, kOffset);
        helper.ExecuteSubmissionImmediately();

        rb->Invalidate();
        const std::byte *view = rb->GetVMAddress();
        bool ok = true;
        for (size_t i = 0; i < kSize; ++i) {
            std::byte expected = (i >= kOffset && i < kOffset + kChunk) ? std::byte{0x77} : std::byte{0x01};
            if (view[i] != expected) {
                std::cerr << "FAILED: partial upload byte mismatch at " << i << " (got "
                          << std::to_integer<int>(view[i]) << ")" << std::endl;
                ok = false;
                break;
            }
        }
        CHECK(ok);
    }

    // Case 10: a blocking submission leaves no parked resources behind — its
    // staging is released in the same cycle, not retained for a later epoch.
    {
        const uint32_t baseline = LiveAllocationCount(allocator_state);
        helper.EnqueueBufferSubmission(*target, data);
        CHECK(LiveAllocationCount(allocator_state) == baseline + 1u && "staging must be alive before submission");
        helper.ExecuteSubmissionImmediately();
        CHECK(epoch_tracker.GetParkedResourceCount() == 0u && "a blocking submission must leave nothing parked");
        CHECK(
            LiveAllocationCount(allocator_state) == baseline
            && "the blocking submission's staging must be freed, not parked"
        );
    }

    // Case 11: a deferred batch's staging is retained until its fence is waited,
    // then released at that reap rather than parked for the completed prefix.
    {
        const uint32_t baseline = LiveAllocationCount(allocator_state);
        helper.EnqueueBufferSubmission(*target, data);
        helper.ExecuteSubmission(Rhi::TimelineSignal{Rhi::FromVulkan(timeline.get()), 10});
        CHECK(LiveAllocationCount(allocator_state) == baseline + 1u && "staging must survive until the reap");
        helper.OnBatchComplete();
        CHECK(epoch_tracker.GetParkedResourceCount() == 0u && "reaping must not park the batch's staging");
        CHECK(
            LiveAllocationCount(allocator_state) == baseline && "the reaped batch's staging must be freed, not parked"
        );
    }

    // The helper reported exactly the epochs it opened, and none of them are
    // left outstanding.
    CHECK(epoch_tracker.GetOutstandingEpochCount() == 0u && "every epoch the helper opened must be reported");

    device.waitIdle();
    epoch_tracker.ReleaseAllParked();
    CHECK(epoch_tracker.GetParkedResourceCount() == 0u);
    if (!g_pass) {
        std::cerr << "Rhi::SubmissionHelper standalone test FAILED." << std::endl;
        return 1;
    }
    std::cout << "Rhi::SubmissionHelper standalone test PASSED." << std::endl;
    return 0;
}
