#ifndef ENGINE_RHI_FENCE_INCLUDED
#define ENGINE_RHI_FENCE_INCLUDED

#include "Rhi/RhiTypes.h"
#include "Rhi/rhi_export.h"

#include <cstdint>
#include <memory>
#include <string_view>

namespace Engine::Rhi {

    class DeviceInterface;

    /// @brief Per-backend bookkeeping hooks on the flattened fence handle.
    ///
    /// A backend that flattens its fence state into the handle defines these for its
    /// own state so its device context can stamp the fence on submit and answer polls
    /// from the stamp; the seam itself never calls them. Declared at namespace scope
    /// so callers can find them; the `friend` declarations on `Fence` are what grant
    /// access to its state.
    std::uint64_t FenceSubmissionStampOf(FenceHandle handle) noexcept;
    void FenceStampWithSubmission(FenceHandle handle, std::uint64_t submission_id) noexcept;
    bool FenceIsStampedForSubmission(FenceHandle handle) noexcept;
    bool FenceStampIsCompleteAgainst(FenceHandle handle, std::uint64_t last_completed_id) noexcept;

    /**
     * @brief A device-side flag the host can wait on.
     *
     * A fence is signalled when everything submitted with it has completed, which
     * is the only thing a frame loop needs from one: reset it before submitting,
     * hand it to `Submit`, then wait for it. Ownership is the object's, so a
     * submitted fence outlives the call that created it without anyone tracking
     * pairs of create/destroy.
     *
     * @note Movable but non-copyable.
     */
    class RHI_API Fence {
    protected:
        struct impl;
        std::unique_ptr<impl> pimpl;

        Fence(std::unique_ptr<impl> p) noexcept;

        /// @brief The submission stamp the handle wraps, as the owning backend books it.
        ///
        /// A backend that flattens its fence state into the handle defines these for
        /// its own state so its device context can stamp the fence on submit and answer
        /// polls from the stamp; the seam itself never calls them.
        friend std::uint64_t FenceSubmissionStampOf(FenceHandle handle) noexcept;
        friend void FenceStampWithSubmission(FenceHandle handle, std::uint64_t submission_id) noexcept;
        friend bool FenceIsStampedForSubmission(FenceHandle handle) noexcept;
        friend bool FenceStampIsCompleteAgainst(FenceHandle handle, std::uint64_t last_completed_id) noexcept;

    public:
        /**
         * @brief Create a fence.
         *
         * @param device_interface The device that owns it.
         * @param signaled Whether it starts signalled. A fence handed to a first
         * `Submit` before anything has been waited on has to start signalled, or
         * the first wait blocks forever.
         * @param name A debug name, shown by validation and capture tools.
         */
        static Fence Create(const DeviceInterface &device_interface, bool signaled, std::string_view name = {});

        ~Fence();

        Fence(const Fence &) = delete;
        Fence &operator=(const Fence &) = delete;
        Fence(Fence &&) noexcept;
        Fence &operator=(Fence &&) noexcept;

        /// @brief The portable handle, for `Submit` and `WaitForFence`.
        FenceHandle GetHandle() const noexcept;

        /// @brief Whether everything submitted with it has completed.
        bool IsSignaled() const;

        /// @brief Return it to the unsignalled state, ready for the next submission.
        void Reset();
    };
} // namespace Engine::Rhi

#endif // ENGINE_RHI_FENCE_INCLUDED
