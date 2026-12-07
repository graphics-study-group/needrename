#include "Rhi/Device/DeviceContext.h"

#include "Rhi/Backend/WebGPU/Command/RecordingState.h"
#include "Rhi/Backend/WebGPU/WgpuHandles.h"
#include "Rhi/Backend/WebGPU/WgpuStructs.h"
#include "Rhi/Device/AllocatorState.h"
#include "Rhi/Device/Fence.h"
#include "Rhi/Device/Semaphore.h"
#include "Rhi/Pipeline/ComputeKernel.h"
#include "Rhi/Resource/DescriptorArena.h"
#include "Rhi/Resource/ImmutableResourceCache.h"
#include "Rhi/Submission/EpochTracker.h"

#include <SDL3/SDL.h>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <webgpu/webgpu.h>

namespace Engine::Rhi {
    namespace {
        /// @brief The process's device, queue and instance, registered by the device context.
        WGPUDevice g_device = nullptr;
        WGPUQueue g_queue = nullptr;
        WGPUInstance g_instance = nullptr;

        /// @brief What one registered work-done callback carries.
        ///
        /// The identifier lets the callback advance the device's ledger, the ledger
        /// pointer is the slot it advances, and the rider is the submission's
        /// `on_complete` when one rode the submission.
        struct CompletionBookkeeping {
            std::uint64_t id;
            std::uint64_t *ledger;
            std::function<void()> on_complete;
        };
    } // namespace

    void RegisterWgpuDevice(WGPUDevice device, WGPUQueue queue, WGPUInstance instance) noexcept {
        g_device = device;
        g_queue = queue;
        g_instance = instance;
    }

    WGPUDevice RegisteredWgpuDevice() noexcept {
        return g_device;
    }

    WGPUQueue RegisteredWgpuQueue() noexcept {
        return g_queue;
    }

    WGPUInstance RegisteredWgpuInstance() noexcept {
        return g_instance;
    }

    /**
     * @brief The seam's device on a backend with one queue and callback-borne completion.
     *
     * What the standard interface gives is a device, a queue and completion callbacks.
     * It gives no host-waitable fence object, so the fence identity this unit offers is
     * bookkeeping: every real submit takes an identifier, registers the work-done
     * callback that observes its completion, and stamps the caller's fence with the
     * identifier. The ledger below is what polls and waits read, and what idle answers
     * from. The seam's timeline semaphore is still absent and SignalSemaphore says so.
     *
     * There is no compute kernel cache here either, and the reason is a shape rather
     * than an omission: the seam's kernel is built from raw SPIR-V words, and this
     * backend receives WGSL through the bake. RequestComputeKernelFromModule is the
     * entry point that fits, and it needs a compute pipeline, which is the unit after
     * the buffers and textures.
     */
    struct DeviceContext::impl {
        /// Declared first: everything below reads the device through it.
        std::unique_ptr<DeviceInterface> device_interface{};
        std::unique_ptr<AllocatorState> allocator_state{};
        DeviceCapabilities capabilities{};
        std::unique_ptr<ImmutableResourceCache> immutable_resource_cache{};
        std::unique_ptr<DescriptorArena> descriptor_arena{};
        /// Declared last so that it is destroyed first: releasing the resources parked
        /// in it needs the allocator and the device to be alive.
        std::unique_ptr<EpochTracker> epoch_tracker{};
        /// The completion ledger. `next_submission_id` is handed out on every real
        /// submit; `last_completed_id` is advanced only by the work-done callback each
        /// submit registers. On an ordered queue, a fence stamped with id N is complete
        /// exactly when `last_completed_id >= N`, and the device is idle exactly when
        /// `last_completed_id == next_submission_id - 1`.
        /// Identifiers start at one, not zero: the ledger's zero is the "nothing has
        /// completed yet" state, and a submission stamped zero would read as complete
        /// against it before its own work-done callback was ever observed.
        std::uint64_t next_submission_id{1};
        std::uint64_t last_completed_id{0};
        /// Compute kernels by module identity, owned here so a caller gets the same one back.
        std::map<std::string, std::unique_ptr<ComputeKernel>> compute_kernels{};
    };

    DeviceContext::DeviceContext(DeviceInterface::DeviceConfiguration cfg) : pimpl(std::make_unique<impl>()) {
        SDL_LogInfo(SDL_LOG_CATEGORY_RENDER, "webgpu: creating DeviceInterface");
        pimpl->device_interface = std::make_unique<DeviceInterface>(std::move(cfg));
        // The encoder records against the device without owning one, so the device and its
        // queue are registered here, where the process's only device is created.
        RegisterWgpuDevice(
            ToWgpuDevice(pimpl->device_interface->GetDevice()),
            wgpuDeviceGetQueue(ToWgpuDevice(pimpl->device_interface->GetDevice())),
            ToWgpuInstance(pimpl->device_interface->GetInstance())
        );
        SDL_LogInfo(SDL_LOG_CATEGORY_RENDER, "webgpu: DeviceInterface ready");
        SDL_LogInfo(SDL_LOG_CATEGORY_RENDER, "webgpu: creating cache");
        pimpl->immutable_resource_cache =
            std::make_unique<ImmutableResourceCache>(pimpl->device_interface->GetDevice());
        SDL_LogInfo(SDL_LOG_CATEGORY_RENDER, "webgpu: creating allocator");
        pimpl->allocator_state = std::make_unique<AllocatorState>(*pimpl->device_interface);
        SDL_LogInfo(SDL_LOG_CATEGORY_RENDER, "webgpu: creating tracker");
        pimpl->epoch_tracker = std::make_unique<EpochTracker>(pimpl->device_interface->GetDevice());
        // The arena reads the tracker and the cache, so both must exist first.
        SDL_LogInfo(SDL_LOG_CATEGORY_RENDER, "webgpu: creating arena");
        pimpl->descriptor_arena = std::make_unique<DescriptorArena>(*this);

        pimpl->allocator_state->SetRetireSink(pimpl->epoch_tracker.get());

        // The four the seam asks about, from the one limits block the device reports.
        // `wgpuDeviceGetLimits` takes an out-parameter and returns whether it filled it.
        WGPULimits limits{};
        if (!wgpuDeviceGetLimits(ToWgpuDevice(pimpl->device_interface->GetDevice()), &limits)) {
            SDL_LogError(SDL_LOG_CATEGORY_RENDER, "WebGPU: the device did not report its limits.");
        }
        pimpl->capabilities =
            DeviceCapabilities{// Push constants have no equivalent: a kernel parameter block is a uniform
                               // buffer here, so the seam sees zero rather than a lie.
                               .max_push_constant_bytes = 0,
                               .uniform_buffer_offset_alignment = limits.minUniformBufferOffsetAlignment,
                               .max_storage_buffer_range = limits.maxStorageBufferBindingSize,
                               .max_compute_invocations = limits.maxComputeInvocationsPerWorkgroup,
                               .max_bind_groups = limits.maxBindGroups
            };
        SDL_LogInfo(SDL_LOG_CATEGORY_RENDER, "WebGPU device context ready.");
    }

    DeviceContext::~DeviceContext() = default;

    const DeviceCapabilities &DeviceContext::GetCapabilities() const noexcept {
        return pimpl->capabilities;
    }

    DeviceInterface &DeviceContext::GetDeviceInterface() noexcept {
        return *pimpl->device_interface;
    }
    const DeviceInterface &DeviceContext::GetDeviceInterface() const noexcept {
        return *pimpl->device_interface;
    }

    AllocatorState &DeviceContext::GetAllocatorState() noexcept {
        return *pimpl->allocator_state;
    }
    const AllocatorState &DeviceContext::GetAllocatorState() const noexcept {
        return *pimpl->allocator_state;
    }

    ImmutableResourceCache &DeviceContext::GetIRCache() noexcept {
        return *pimpl->immutable_resource_cache;
    }
    const ImmutableResourceCache &DeviceContext::GetIRCache() const noexcept {
        return *pimpl->immutable_resource_cache;
    }

    DescriptorArena &DeviceContext::GetDescriptorArena() noexcept {
        return *pimpl->descriptor_arena;
    }
    const DescriptorArena &DeviceContext::GetDescriptorArena() const noexcept {
        return *pimpl->descriptor_arena;
    }

    ComputeKernelCache &DeviceContext::GetComputeKernelCache() noexcept {
        // No kernel cache exists on this backend, and a reference to nothing is not a
        // useful error. This stops and says why rather than returning one.
        SDL_LogError(
            SDL_LOG_CATEGORY_RENDER,
            "WebGPU: there is no compute kernel cache on this backend. A kernel is built "
            "from WGSL through RequestComputeKernelFromModule once compute pipelines exist."
        );
        std::terminate();
    }

    const ComputeKernelCache &DeviceContext::GetComputeKernelCache() const noexcept {
        return const_cast<DeviceContext *>(this)->GetComputeKernelCache();
    }

    ComputeKernel &DeviceContext::RequestComputeKernel(
        std::string_view, const std::vector<std::uint32_t> &, std::string_view
    ) {
        SDL_LogError(
            SDL_LOG_CATEGORY_RENDER,
            "WebGPU: RequestComputeKernel takes SPIR-V words, which this backend cannot use. "
            "Use RequestComputeKernelFromModule."
        );
        std::terminate();
    }

    ComputeKernel &DeviceContext::RequestComputeKernelFromModule(
        std::string_view module_id,
        ShaderModuleHandle module,
        const ShaderInterfaceDescription &description,
        std::string_view entry_point,
        std::string_view debug_name
    ) {
        const std::string key{module_id};
        if (auto itr = pimpl->compute_kernels.find(key); itr != pimpl->compute_kernels.end()) {
            return *itr->second;
        }
        // `new` rather than `make_unique`: the constructor is private, and only the friend
        // context here can call it.
        auto kernel = std::unique_ptr<ComputeKernel>(new ComputeKernel(*this));
        // The description is what the bake wrote; the entry point this device was asked for
        // wins when the two name different functions.
        ShaderInterfaceDescription effective = description;
        if (!entry_point.empty()) {
            effective.entry_point = std::string{entry_point};
        }
        kernel->CreateFromModule(module, effective, debug_name);
        ComputeKernel &result = *pimpl->compute_kernels.emplace(key, std::move(kernel)).first->second;
        return result;
    }

    ComputeKernel *DeviceContext::FindComputeKernel(std::string_view module_id) noexcept {
        auto itr = pimpl->compute_kernels.find(std::string{module_id});
        return itr == pimpl->compute_kernels.end() ? nullptr : itr->second.get();
    }

    EpochTracker &DeviceContext::GetEpochTracker() noexcept {
        return *pimpl->epoch_tracker;
    }
    const EpochTracker &DeviceContext::GetEpochTracker() const noexcept {
        return *pimpl->epoch_tracker;
    }

    DeviceHandle DeviceContext::GetDevice() const noexcept {
        return pimpl->device_interface->GetDevice();
    }

    void DeviceContext::WaitForIdle() {
        // The ledger answers whether the queue has drained: everything handed to it has
        // been observed complete exactly when the callback of the last registered
        // submission has run. A device with nothing outstanding skips the wait entirely,
        // and registration always follows a real submit, so the callback will in fact
        // fire - the idle-queue case where one was seen not to cannot arise.
        const std::uint64_t last_id = pimpl->next_submission_id - 1;
        if (pimpl->next_submission_id > 0 && pimpl->last_completed_id < last_id) {
            WGPUInstance instance = ToWgpuInstance(pimpl->device_interface->GetInstance());
            WGPUQueue queue = wgpuDeviceGetQueue(ToWgpuDevice(GetDevice()));
            // The drain rides the same wait the fence wait uses: arm a wait-only work-done
            // future covering the outstanding work, hand the wait to `wgpuInstanceWaitAny`
            // - one blocking wait on the desktop, one asyncify suspension of this stack on
            // the browser - and pump once for the ledger callback the wait itself cannot
            // deliver. The loop stays as the safety net: a round re-arms rather than
            // sleeps, and a fully-observed queue costs no round at all. The null guards
            // are unreachable after device creation, which registers both before any
            // submit can exist.
            while (pimpl->last_completed_id < last_id && instance != nullptr && queue != nullptr) {
                bool done = false;
                WGPUQueueWorkDoneCallbackInfo info{};
                info.mode = WGPUCallbackMode_WaitAnyOnly;
                info.callback = [](WGPUQueueWorkDoneStatus status, WGPUStringView, void *userdata1, void *) {
                    if (status != WGPUQueueWorkDoneStatus_Success) {
                        SDL_LogError(
                            SDL_LOG_CATEGORY_RENDER,
                            "WebGPU: a waited-for submission completed with status %d.",
                            static_cast<int>(status)
                        );
                    }
                    *static_cast<bool *>(userdata1) = true;
                };
                info.userdata1 = &done;
                WGPUFutureWaitInfo wait_info{};
                wait_info.future = wgpuQueueOnSubmittedWorkDone(queue, info);
                // The drain has no give-up budget: `UINT64_MAX` waits until the work the
                // future covers resolves (the browser port clamps it to exactly that), and
                // a round only re-arms while the ledger still trails the newest submission.
                static_cast<void>(wgpuInstanceWaitAny(instance, 1, &wait_info, UINT64_MAX));
                // The wait delivers only the future it was handed; the ledger callback
                // rides AllowProcessEvents, so this pump is the observation round the
                // drain condition reads.
                wgpuInstanceProcessEvents(instance);
            }
        }
        pimpl->epoch_tracker->ReleaseAllParked();
        pimpl->descriptor_arena->OnDeviceIdle();
    }

    void DeviceContext::PumpCompletions() {
        wgpuInstanceProcessEvents(ToWgpuInstance(pimpl->device_interface->GetInstance()));
    }

    void DeviceContext::UpdateDescriptorSets(std::span<const WriteDescriptorSet>) {
        SDL_LogError(
            SDL_LOG_CATEGORY_RENDER,
            "WebGPU: UpdateDescriptorSets has no meaning here. A bind group is created "
            "with its contents rather than written into afterwards; see "
            "DescriptorArena::Acquire."
        );
    }

    void DeviceContext::Submit(const Submission &submission, FenceHandle fence) {
        // The standard interface has one queue and no dependencies: a submission is an
        // ordered list of finished command buffers, and "wait for this semaphore" has no
        // meaning because nothing else can be in flight on a different queue.
        //
        // Host writes that no caller flushed are published here, before the queue sees the
        // commands that read them. That is the whole of the rule design D8 states: a caller writes
        // through the window, and the submission is what makes the write visible.
        pimpl->allocator_state->FlushPendingHostWrites();

        std::vector<WGPUCommandBuffer> commands;
        // Parallel to `commands`: the recording that staged constants for that command buffer, or
        // null. A command buffer with no constants needs no queue write at all.
        std::vector<RecordingState *> staged;
        commands.reserve(submission.command_buffers.size());
        staged.reserve(submission.command_buffers.size());
        for (const CommandBufferHandle &handle : submission.command_buffers) {
            WGPUCommandBuffer buffer = ToWgpuFinishedBuffer(handle);
            if (buffer == nullptr) {
                SDL_LogError(
                    SDL_LOG_CATEGORY_RENDER, "WebGPU: a submitted command buffer was never finished. Call End first."
                );
                continue;
            }
            commands.push_back(buffer);
            RecordingState *recording = FindFinishedRecordingState(buffer);
            staged.push_back(recording != nullptr && HasStagedConstants(*recording) ? recording : nullptr);
        }
        if (commands.empty()) {
            // Nothing handed to the queue: no work can complete, so no identifier is
            // consumed, no callback is registered, and the caller's fence stays unstamped
            // - it keeps answering whatever it answered before this call.
            return;
        }

        WGPUQueue queue = wgpuDeviceGetQueue(ToWgpuDevice(GetDevice()));
        // One identifier per `Submit` call, even though the work may leave in several
        // segments below: the segments are one submission's batch, and the fence the
        // caller handed over names the whole batch.
        const std::uint64_t submission_id = pimpl->next_submission_id++;

        // Publish and submit in segments with at most one constant-bearing command buffer each.
        // Every command buffer's device windows start at zero, so publishing two of them before
        // one submit would overwrite the first one's bytes. Splitting the submit is what keeps
        // the order write-A/submit-A/write-B/submit-B, which is the order design D3 relies on;
        // a submission whose command buffers carry no constants stays a single submit.
        size_t begin = 0;
        while (begin < commands.size()) {
            size_t staged_index = commands.size();
            for (size_t index = begin; index < commands.size(); index++) {
                if (staged[index] != nullptr) {
                    staged_index = index;
                    break;
                }
            }
            const size_t end = staged_index == commands.size() ? commands.size() - 1 : staged_index;
            if (staged_index != commands.size()) {
                // Immediately before the submission that reads them: a queue write is ordered
                // against the submissions on the same queue, and it copies the bytes before it
                // returns, so the host staging can be recycled straight afterwards.
                PublishStagedConstants(*staged[staged_index]);
            }
            wgpuQueueSubmit(queue, static_cast<uint32_t>(end - begin + 1), commands.data() + begin);
            CountQueueSubmit();
            if (staged_index != commands.size()) {
                RecycleStagedConstants(*staged[staged_index]);
            }
            begin = end + 1;
        }

        // Arm the submission's readback windows here, after the queue submit, and
        // nowhere else. The order is load-bearing: an idle buffer's map resolves
        // immediately (there is no submitted use for it to wait for), so arming
        // before the submit would open the window before the copy is guaranteed;
        // armed after the submit, the map's resolve condition ("all submitted uses
        // of the buffer complete") covers the submission's own copy, and on the one
        // ordered queue that is exactly the submission's completion. This also runs
        // in caller code, outside the device's event dispatch - the one context this
        // port accepts map requests from. An empty submit returned above, so the
        // list is ignored exactly when no work exists to observe.
        for (BufferAllocation *allocation : submission.readbacks) {
            if (allocation == nullptr) {
                continue;
            }
            if (!allocation->GetMemoryType().Test(BufferTypeBits::ReadbackFromDevice)) {
                // A declaration the trust of `waits` and `signals` cannot honor here:
                // the map would resolve against bytes no submission wrote. Reported,
                // and the buffer is left unarmed.
                SDL_LogError(
                    SDL_LOG_CATEGORY_RENDER,
                    "WebGPU: a submission declared readback on buffer (identity %llu) that is "
                    "not a readback target; it was not armed.",
                    static_cast<unsigned long long>(allocation->GetIdentity().GetValue())
                );
                continue;
            }
            allocation->ArmReadback();
        }

        // The work-done callback is the completion observation, so it registers here at
        // submit time rather than lazily at wait time: on the ordered queue, "all work up
        // to submission N is done" is exactly the per-submission semantics a Vulkan fence
        // carries. The callback advances the ledger and, when the submission rides one,
        // runs `on_complete`.
        auto *bookkeeping = new CompletionBookkeeping{
            .id = submission_id,
            .ledger = &pimpl->last_completed_id,
            .on_complete = submission.on_complete
        };
        WGPUQueueWorkDoneCallbackInfo info{};
        info.mode = WGPUCallbackMode_AllowProcessEvents;
        info.callback = [](WGPUQueueWorkDoneStatus status, WGPUStringView, void *userdata1, void *) {
            auto *done = static_cast<CompletionBookkeeping *>(userdata1);
            if (status != WGPUQueueWorkDoneStatus_Success) {
                SDL_LogError(
                    SDL_LOG_CATEGORY_RENDER,
                    "WebGPU: a submission completed with status %d.",
                    static_cast<int>(status)
                );
            }
            // The ledger keeps the highest completed identifier: an ordered queue
            // completes work in submission order, so any callback carrying an older
            // id cannot move the ledger backwards.
            if (*done->ledger < done->id) {
                *done->ledger = done->id;
            }
            if (done->on_complete) {
                done->on_complete();
            }
            delete done;
        };
        info.userdata1 = bookkeeping;
        wgpuQueueOnSubmittedWorkDone(queue, info);

        // Stamp the caller's fence with the identifier of the submission that carried it,
        // so a poll or wait of that fence answers this submission's own completion.
        FenceStampWithSubmission(fence, submission_id);
    }

    bool DeviceContext::WaitForFence(FenceHandle fence, uint64_t timeout) {
        // The fence carries the identifier of the submission that stamped it, and the
        // ledger holds the highest submission observed complete. A poll is therefore two
        // integer reads, and a wait hands the caller's budget to the platform's future
        // wait on a wait-only future of its own; the submit-time registration already
        // observes completion for the ledger, so the wait arms nothing but that future.
        if (FenceStampIsCompleteAgainst(fence, pimpl->last_completed_id)) {
            return true;
        }
        if (timeout == 0) {
            // A poll is a flag read: no pumping, no sleep, no registration.
            return false;
        }
        if (!FenceIsStampedForSubmission(fence)) {
            // A reset, not-yet-restamped fence has nothing in flight that can complete
            // it; waiting on it can never be satisfied.
            return false;
        }
        WGPUInstance instance = ToWgpuInstance(pimpl->device_interface->GetInstance());
        // A wait-only callback is one the platform delivers by blocking the waiter, which is what
        // `wgpuInstanceWaitAny` does on both targets: the caller's budget is handed to the platform
        // instead of being spent in a loop that sleeps and re-asks. On the desktop the call blocks
        // in the kernel; on the browser it is one asyncify suspension of this stack, woken by the
        // future's own promise - and a `UINT64_MAX` budget reaches the port's wait-until-completion
        // clamp, so a registered submission cannot be failed by a clock.
        WGPUQueue queue = wgpuDeviceGetQueue(ToWgpuDevice(pimpl->device_interface->GetDevice()));
        if (queue == nullptr) {
            return false;
        }
        bool done = false;
        WGPUQueueWorkDoneCallbackInfo info{};
        info.mode = WGPUCallbackMode_WaitAnyOnly;
        info.callback = [](WGPUQueueWorkDoneStatus status, WGPUStringView, void *userdata1, void *) {
            if (status != WGPUQueueWorkDoneStatus_Success) {
                SDL_LogError(
                    SDL_LOG_CATEGORY_RENDER,
                    "WebGPU: a waited-for submission completed with status %d.",
                    static_cast<int>(status)
                );
            }
            *static_cast<bool *>(userdata1) = true;
        };
        info.userdata1 = &done;
        WGPUFutureWaitInfo wait_info{};
        wait_info.future = wgpuQueueOnSubmittedWorkDone(queue, info);
        if (instance != nullptr) {
            // The wait itself dispatches the instance's events, so the callback runs on this
            // thread before the call returns.
            const WGPUWaitStatus status = wgpuInstanceWaitAny(instance, 1, &wait_info, timeout);
            if (status == WGPUWaitStatus_TimedOut) {
                return false;
            }
            // The wait delivers only the future it was handed: the ledger callback registered
            // at submit time and the submission's readback windows ride AllowProcessEvents
            // callbacks, which this platform delivers on the next process-events round, not
            // inside the wait. One round here is the delivery round that belongs to the
            // caller's completion wait - so a caller that observes completion reads an open
            // window.
            wgpuInstanceProcessEvents(instance);
        }
        if (!done) {
            // No instance to wait on: answer from the callback if it already ran, otherwise say
            // the work has not been observed to complete rather than reporting a completion that
            // was never observed.
            return false;
        }
        return true;
    }

    void DeviceContext::SignalSemaphore(const TimelineSignal &) {
        // Reported once, not once per frame: the renderer signals a semaphore every frame, and a
        // line per frame buries every other diagnostic the page prints. The seam's single ordered
        // queue is what makes the missing signal harmless here, and a repeated message does not
        // make it more true.
        static bool reported = false;
        if (reported) {
            return;
        }
        reported = true;
        SDL_LogError(
            SDL_LOG_CATEGORY_RENDER,
            "WebGPU: SignalSemaphore is not implemented. The standard interface has no "
            "timeline semaphore."
        );
    }
} // namespace Engine::Rhi
