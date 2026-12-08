#ifndef ENGINE_RHI_DEVICEBUFFER_INCLUDED
#define ENGINE_RHI_DEVICEBUFFER_INCLUDED

#include "Rhi/Device/BindingRef.h"
#include "Rhi/Device/MemoryAllocation.h"
#include "Rhi/Device/MemoryTypes.h"
#include "Rhi/RhiTypes.h"
#include "Rhi/rhi_export.h"

#include <memory>
#include <string>

namespace vk {
    class Buffer;
}

namespace Engine::Rhi {

    class BufferAllocation;
    class AllocatorState;

    /**
     *  @brief A buffer with allocated memory, which could be directly used by the device.
     * Call named constructors to get an instance.
     *
     * @note Movable but non-copyable.
     */
    class RHI_API DeviceBuffer {
    protected:
        DeviceBuffer(BufferAllocation &&alloc, size_t size, const std::string &name = "");

    public:
        virtual ~DeviceBuffer() = default;

        DeviceBuffer(const DeviceBuffer &) = delete;
        void operator=(const DeviceBuffer &) = delete;

        DeviceBuffer(DeviceBuffer &&) noexcept = default;
        DeviceBuffer &operator=(DeviceBuffer &&) noexcept = default;

        /**
         * @brief Create a buffer.
         */
        static DeviceBuffer Create(
            const Rhi::AllocatorState &allocator, BufferType type, size_t size, const std::string &name = ""
        );
        /**
         * @brief Create a buffer with host side details on heap,
         * and return a uniquely owning pointer to the buffer.
         *
         * Cast the `unique_ptr` to `shared_ptr` if necessary.
         */
        static std::unique_ptr<DeviceBuffer> CreateUnique(
            const Rhi::AllocatorState &allocator, BufferType type, size_t size, const std::string &name = ""
        );

        /// @brief Get the underlying Vulkan buffer object.
        BufferHandle GetBuffer() const;

        /**
         * @brief Get this buffer's binding reference: its handle plus its
         * never-reused identity.
         *
         * Anything that keys, caches or compares bound resources must use this
         * instead of `GetBuffer()`: a handle value is recycled by the driver
         * after the buffer is destroyed, an identity never is. Replacing the
         * storage in place yields a reference with a new identity.
         */
        BufferRef GetBufferRef() const;

        /**
         * @brief Get the buffer's allocated capacity in bytes.
         *
         * The result is a capacity, not a logical element count: it may exceed
         * the amount of data the buffer currently holds. A caller that needs a
         * logical bound must supply it explicitly, and must never derive a
         * dispatch geometry or a valid-input bound from this value.
         */
        size_t GetSize() const;

        /**
         * @brief Get the pointer to the mapped address in the
         * virtual memory of this process.
         *
         * The pointer is automatically unmapped on deconstruction.
         * You don't need to match `Unmap()` manually before
         * cleaning up.
         */
        std::byte *GetVMAddress();

        /// @brief Arm this buffer's readback window for delivery at the owning
        /// submission's completion (see `BufferAllocation::ArmReadback`).
        ///
        /// Called by the backend when a submission listing this buffer in its
        /// `readbacks` is handed to the queue; callers declare readbacks on the
        /// submission rather than calling this.
        void ArmReadback();

        /// @brief Read the delivered readback window, or null while it is undelivered.
        ///
        /// The poll-shaped read: observe the submission's completion, then read here.
        /// No side effects on any backend; a null answer means the window has not been
        /// delivered yet.
        std::byte *GetReadbackAddress() const;

        /// @brief Give a readback buffer back to the device once its contents have been read.
        ///
        /// A buffer that is still mapped cannot be written by the device, so a read-back buffer
        /// that is reused frame after frame is unmapped here before the next copy targets it.
        void ReleaseReadback();

        /// @brief The memory allocation this buffer owns, for callers that declare
        /// readbacks on a submission.
        ///
        /// A submission's `readbacks` field names allocations, and a caller that
        /// recorded the copies knows which buffers they target - this is how the
        /// declaration is filled. Treat the reference as read bookkeeping, not as a
        /// second handle onto the buffer.
        BufferAllocation *GetAllocation() noexcept {
            return &allocation;
        }

        /**
         * @brief Flush the memory write to be visible on device.
         *
         * Generally you don't need to manually call this member, as memories
         * that need to be flushed are usually coherent.
         *
         * @param offset Offset of the region to be flushed
         * @param size Size of the region to be flushed,
         * or whole region if 0.
         */
        void Flush(size_t offset = 0, size_t size = 0) const;

        /**
         * @brief Invalidate the memory so that device write are visible on host.
         *
         *
         * Generally you don't need to manually call this member, as memories that
         * need to be invalidated are usually coherent.
         *
         * @param offset Offset of the region to be invalidated
         *
         * @param size Size of the region to be invalidated, or whole region if 0.
         */
        void Invalidate(size_t offset = 0, size_t size = 0) const;

        /**
         * @brief Get the memory type assigned to the buffer when allocated.
         */
        BufferType GetType() const noexcept;

    protected:
        /**
         * @brief Replace the buffer's storage in place, keeping the buffer object
         * at the same address.
         *
         * The replacement is allocated before the previous storage is released,
         * and the released allocation takes the allocator's usual retirement
         * path: with a retirement facility installed it is parked under the
         * submission epoch instead of being freed; without one it is destroyed
         * immediately.
         *
         * The buffer's contents are discarded and `GetBuffer()` /
         * `GetVMAddress()` obtained before the call are invalidated. Any
         * reference to the buffer object itself survives.
         *
         * @param allocator The allocator the replacement storage is allocated from.
         * @param bytes Size of the replacement storage.
         */
        void ReallocateStorage(const Rhi::AllocatorState &allocator, size_t bytes);

        size_t m_size{0ULL};
        BufferAllocation allocation;
        std::string m_name = "";
    };
} // namespace Engine::Rhi

#endif // ENGINE_RHI_DEVICEBUFFER_INCLUDED
