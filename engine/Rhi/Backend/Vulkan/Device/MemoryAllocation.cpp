#include "Rhi/Device/MemoryAllocation.h"

#include "Rhi/Backend/Vulkan/VulkanHandles.h"

#include "Rhi/Device/BindingRef.h"
#include "Rhi/Submission/EpochTracker.h"

#include <vk_mem_alloc.h>
#include <vulkan/vulkan.hpp>

namespace Engine::Rhi {
    struct ImageAllocation::impl {
        vk::Image image;
        ImageMemoryType type;
        /// @brief Issued once, when this image is created.
        VulkanIdentity identity{MintVulkanIdentity()};
    };

    void ImageAllocation::Destory() noexcept {
        if (pimpl) {
            if (pimpl->image) {
                vmaDestroyImage(
                    static_cast<VmaAllocator>(GetAllocator()), pimpl->image, static_cast<VmaAllocation>(GetAllocation())
                );
            }
            pimpl.reset();
        }
    }

    ImageAllocation::ImageAllocation(ImageHandle image, void *allocation, void *allocator, ImageMemoryType type) :
        VmaMemoryAllocation(allocation, allocator), pimpl(std::make_unique<impl>(ToVulkanImage(image), type)) {
    }
    ImageAllocation::~ImageAllocation() {
        Destory();
    }

    ImageAllocation::ImageAllocation(ImageAllocation &&other) noexcept :
        VmaMemoryAllocation(std::move(other)), pimpl(nullptr) {
        std::swap(pimpl, other.pimpl);
    }

    ImageAllocation &ImageAllocation::operator=(ImageAllocation &&other) noexcept {
        if (&other != this) {
            Destory();
            this->VmaMemoryAllocation::operator=(std::move(other));
            std::swap(this->pimpl, other.pimpl);
        }
        return *this;
    }

    ImageHandle ImageAllocation::GetImage() const noexcept {
        assert(pimpl);
        return FromVulkan(pimpl->image);
    }
    ImageMemoryType ImageAllocation::GetMemoryType() const noexcept {
        assert(pimpl);
        return pimpl->type;
    }
    VulkanIdentity ImageAllocation::GetIdentity() const noexcept {
        assert(pimpl);
        return pimpl->identity;
    }

    struct BufferAllocation::impl {
        vk::Buffer buffer;
        BufferType type;
        std::byte *mapped_ptr;
        /// @brief Optional tracker that takes ownership on destruction. Cleared
        /// before the hand-off so the tracker can destroy the allocation itself.
        EpochTracker *retire_sink;
        /// @brief Issued once, when this buffer is created. A replacement
        /// allocation issues a new one.
        VulkanIdentity identity{MintVulkanIdentity()};
    };
    void BufferAllocation::Destroy() noexcept {
        if (pimpl && pimpl->buffer) {
            if (pimpl->retire_sink) {
                // Hand the allocation over instead of freeing it. The tracker is
                // cleared first so that the allocation it now owns destroys
                // itself for real (and cannot re-enter the tracker).
                EpochTracker *tracker = pimpl->retire_sink;
                pimpl->retire_sink = nullptr;
                tracker->Retire(std::move(*this));
                return;
            }
            if (pimpl->mapped_ptr) {
                vmaUnmapMemory(static_cast<VmaAllocator>(GetAllocator()), static_cast<VmaAllocation>(GetAllocation()));
            }
            vmaDestroyBuffer(
                static_cast<VmaAllocator>(GetAllocator()), pimpl->buffer, static_cast<VmaAllocation>(GetAllocation())
            );
            pimpl.reset();
        }
    }
    BufferAllocation::BufferAllocation(
        BufferHandle buffer, void *allocation, void *allocator, BufferType type, EpochTracker *sink
    ) :
        VmaMemoryAllocation(allocation, allocator),
        pimpl(std::make_unique<impl>(ToVulkanBuffer(buffer), type, nullptr, sink)) {
    }
    BufferAllocation::~BufferAllocation() {
        if (m_track_slot) {
            *m_track_slot = nullptr;
        }
        Destroy();
    }
    BufferAllocation::BufferAllocation(BufferAllocation &&other) noexcept :
        VmaMemoryAllocation(std::move(other)), pimpl(nullptr) {
        std::swap(pimpl, other.pimpl);
    }
    BufferAllocation &BufferAllocation::operator=(BufferAllocation &&other) noexcept {
        if (&other != this) {
            this->Destroy();
            this->VmaMemoryAllocation::operator=(std::move(other));
            std::swap(this->pimpl, other.pimpl);
        }
        return *this;
    }
    BufferHandle BufferAllocation::GetBuffer() const noexcept {
        assert(pimpl);
        return FromVulkan(pimpl->buffer);
    }
    VulkanIdentity BufferAllocation::GetIdentity() const noexcept {
        assert(pimpl);
        return pimpl->identity;
    }
    void BufferAllocation::ClearRetireSink() noexcept {
        if (pimpl) pimpl->retire_sink = nullptr;
    }
    std::byte *BufferAllocation::GetVMAddress() {
        assert(pimpl);

        if (pimpl->mapped_ptr) {
            return pimpl->mapped_ptr;
        }
        void *ptr{nullptr};
        vk::detail::resultCheck(
            static_cast<vk::Result>(vmaMapMemory(
                static_cast<VmaAllocator>(GetAllocator()), static_cast<VmaAllocation>(GetAllocation()), &ptr
            )),
            "Cannot map memory."
        );
        pimpl->mapped_ptr = reinterpret_cast<std::byte *>(ptr);
        return pimpl->mapped_ptr;
    }
    void BufferAllocation::SetTrackSlot(std::shared_ptr<BufferAllocation *> slot) noexcept {
        m_track_slot = std::move(slot);
    }

    bool BufferAllocation::IsHostWritePending() const noexcept {
        // Every host write on this backend is either coherent or explicitly flushed; there is no
        // host copy that a submission has to publish, so nothing is ever pending.
        return false;
    }

    void BufferAllocation::ArmReadback() {
        // Nothing to arm: the mapping is synchronous and permanent, so the window is
        // open from the moment the allocation exists. The delivery half of the window
        // is the completion rider (the invalidate at the completion observation
        // point), not an arm.
    }

    std::byte *BufferAllocation::GetReadbackAddress() const {
        // The poll-shaped read: the mapped address once the mapping exists, null
        // before it. No side effects - establishing the mapping is the delivery
        // rider's job, not the poll's.
        assert(pimpl);
        return pimpl->mapped_ptr;
    }

    void BufferAllocation::ReleaseReadback() {
        // The window stays open on this backend, and a device write to a buffer this
        // side can read is perfectly legal: a release here is nothing to do.
    }
    void BufferAllocation::FlushMemory(size_t offset, size_t size) const {
        // The write is published here, so nothing is pending any more.
        assert(pimpl);

        if (size == 0) {
            size = vk::WholeSize;
        }
        vk::detail::resultCheck(
            static_cast<vk::Result>(vmaFlushAllocation(
                static_cast<VmaAllocator>(GetAllocator()), static_cast<VmaAllocation>(GetAllocation()), offset, size
            )),
            "Failed to flush mapped memory."
        );
    }
    void BufferAllocation::InvalidateMemory(size_t offset, size_t size) const {
        assert(pimpl);

        if (size == 0) {
            size = VK_WHOLE_SIZE;
        }
        vk::detail::resultCheck(
            static_cast<vk::Result>(vmaInvalidateAllocation(
                static_cast<VmaAllocator>(GetAllocator()), static_cast<VmaAllocation>(GetAllocation()), offset, size
            )),
            "Failed to invalidate mapped memory."
        );
    }
    BufferType BufferAllocation::GetMemoryType() const noexcept {
        assert(pimpl);

        return pimpl->type;
    }
} // namespace Engine::Rhi
