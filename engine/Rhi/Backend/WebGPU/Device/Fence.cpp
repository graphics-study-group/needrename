#include "Rhi/Device/Fence.h"

#include "Rhi/Backend/WebGPU/WgpuHandles.h"
#include "Rhi/Device/DeviceInterface.h"

#include <SDL3/SDL.h>
#include <limits>

namespace Engine::Rhi {
    /**
     * @brief The state a fence on this backend carries.
     *
     * There is no host-waitable fence object here: completion arrives as a callback
     * on the queue. What the device context can promise instead is per-submission
     * bookkeeping - each `Submit` stamps the fence handed to it with the identifier
     * of the submission that carried it, and polls compare that stamp against the
     * device's completion ledger.
     *
     * `last_submission_id` is the stamp. The two bookkeeping values live outside the
     * id space: an unstamped fence reports complete (a fence created signaled matches
     * `vkCreateFence` with VK_FENCE_CREATE_SIGNALED_BIT, and it is the answer a frame
     * loop needs before its first submit), and the reset sentinel makes the window
     * between `Reset` and the next stamp read not-complete, matching `vkResetFences`.
     */
    struct Fence::impl {
        /// Sentinel for "created, never submitted-with": reads complete.
        static constexpr std::uint64_t k_unstamped = std::numeric_limits<std::uint64_t>::max();
        /// Sentinel for "reset, nothing tracks me yet": reads not-complete.
        static constexpr std::uint64_t k_reset_sentinel = k_unstamped - 1;

        std::uint64_t last_submission_id{k_unstamped};
        std::string name{};
    };

    Fence::Fence(std::unique_ptr<impl> p) noexcept : pimpl(std::move(p)) {
    }

    Fence Fence::Create(const DeviceInterface &, bool signaled, std::string_view name) {
        auto state = std::make_unique<impl>();
        // A fence created unsignaled opens the not-complete window from birth: the
        // caller reset it in spirit before its first submission.
        state->last_submission_id = signaled ? Fence::impl::k_unstamped : Fence::impl::k_reset_sentinel;
        state->name = std::string{name};
        return Fence(std::move(state));
    }

    std::uint64_t FenceSubmissionStampOf(FenceHandle handle) noexcept {
        // The handle is this backend's own state pointer; only this unit ever
        // dereferences it. An empty handle names no fence, and a poll of nothing
        // answers "complete" - the answer a caller without a fence needs.
        if (handle.GetValue() == 0) {
            return Fence::impl::k_unstamped;
        }
        return reinterpret_cast<Fence::impl *>(handle.GetValue())->last_submission_id;
    }

    void FenceStampWithSubmission(FenceHandle handle, std::uint64_t submission_id) noexcept {
        // A submit with no fence handed alongside it stamps nothing.
        if (handle.GetValue() == 0) {
            return;
        }
        reinterpret_cast<Fence::impl *>(handle.GetValue())->last_submission_id = submission_id;
    }

    bool FenceIsStampedForSubmission(FenceHandle handle) noexcept {
        // True only when a real submission identifier is on the stamp: neither the
        // "created, never submitted-with" state nor the reset window. An empty handle
        // names no fence and so carries nothing.
        if (handle.GetValue() == 0) {
            return false;
        }
        const std::uint64_t stamp = reinterpret_cast<Fence::impl *>(handle.GetValue())->last_submission_id;
        return stamp != Fence::impl::k_unstamped && stamp != Fence::impl::k_reset_sentinel;
    }

    bool FenceStampIsCompleteAgainst(FenceHandle handle, std::uint64_t last_completed_id) noexcept {
        // The three answers a stamp gives, from the Vulkan fence semantics they mirror:
        // an unstamped fence is signaled, a reset one is not, and a stamped one is
        // complete when the device ledger has reached the submission that carries it.
        if (handle.GetValue() == 0) {
            return true;
        }
        const std::uint64_t stamp = reinterpret_cast<Fence::impl *>(handle.GetValue())->last_submission_id;
        if (stamp == Fence::impl::k_unstamped) {
            return true;
        }
        if (stamp == Fence::impl::k_reset_sentinel) {
            return false;
        }
        return stamp <= last_completed_id;
    }

    Fence::Fence(Fence &&) noexcept = default;
    Fence &Fence::operator=(Fence &&) noexcept = default;
    Fence::~Fence() = default;

    FenceHandle Fence::GetHandle() const noexcept {
        // The handle is the fence's own state, flattened into the seam's integer
        // handle the same way every wgpu pointer is. Its validity equals this
        // object's lifetime, which is the rule a Vulkan fence handle follows.
        return FromWgpu<FenceHandle>(pimpl.get());
    }

    bool Fence::IsSignaled() const {
        return pimpl->last_submission_id == Fence::impl::k_unstamped;
    }

    void Fence::Reset() {
        // Nothing to reset on the device; the stamp is the whole object. Stamping the
        // sentinel is what makes the next wait honest: nothing in flight carries this
        // fence yet.
        pimpl->last_submission_id = Fence::impl::k_reset_sentinel;
    }
} // namespace Engine::Rhi
