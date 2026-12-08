#include "Rhi/Device/AllocatorState.h"
#include "Rhi/Backend/Vulkan/VulkanHandles.h"

#include "Rhi/Backend/Vulkan/VulkanDebugUtils.h"
#include "Rhi/Backend/Vulkan/VulkanImageUtils.h"
#include "Rhi/Device/DeviceInterface.h"

#include <SDL3/SDL.h>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan_hash.hpp>

#include <format>
#include <unordered_map>

namespace {
    constexpr std::tuple<vk::ImageUsageFlags, VmaMemoryUsage> GetImageFlags(Engine::Rhi::ImageMemoryType type) {
        using namespace Engine;
        using namespace Engine::Rhi;
        vk::ImageUsageFlags iuf;

        if (type.Test(ImageMemoryTypeBits::CopyFrom)) iuf |= vk::ImageUsageFlagBits::eTransferSrc;
        if (type.Test(ImageMemoryTypeBits::CopyTo)) iuf |= vk::ImageUsageFlagBits::eTransferDst;
        if (type.Test(ImageMemoryTypeBits::ShaderSampled)) iuf |= vk::ImageUsageFlagBits::eSampled;
        if (type.Test(ImageMemoryTypeBits::ShaderRandomAccess)) iuf |= vk::ImageUsageFlagBits::eStorage;
        if (type.Test(ImageMemoryTypeBits::ColorAttachment)) iuf |= vk::ImageUsageFlagBits::eColorAttachment;
        if (type.Test(ImageMemoryTypeBits::DepthStencilAttachment))
            iuf |= vk::ImageUsageFlagBits::eDepthStencilAttachment;

        return std::make_tuple(iuf, VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE);
    }

    constexpr vk::FormatFeatureFlags GetFormatFeatures(Engine::Rhi::ImageMemoryType type) {
        using namespace Engine;
        using namespace Engine::Rhi;

        vk::FormatFeatureFlags fff{};

        if (type.Test(ImageMemoryTypeBits::CopyFrom)) {
            fff |= vk::FormatFeatureFlagBits::eBlitSrc | vk::FormatFeatureFlagBits::eTransferSrc;
        }
        if (type.Test(ImageMemoryTypeBits::CopyTo)) {
            fff |= vk::FormatFeatureFlagBits::eBlitDst | vk::FormatFeatureFlagBits::eTransferDst;
        }
        if (type.Test(ImageMemoryTypeBits::ShaderSampled)) {
            fff |= vk::FormatFeatureFlagBits::eSampledImage | vk::FormatFeatureFlagBits::eSampledImageFilterLinear;
            if (type.Test(ImageMemoryTypeBits::BackedByBuffer)) {
                fff |= vk::FormatFeatureFlagBits::eUniformTexelBuffer;
            }
        }
        if (type.Test(ImageMemoryTypeBits::ShaderRandomAccess)) {
            fff |= vk::FormatFeatureFlagBits::eStorageImage;
            if (type.Test(ImageMemoryTypeBits::ShaderAtomicAccess)) {
                fff |= vk::FormatFeatureFlagBits::eStorageImageAtomic;
            }
            if (type.Test(ImageMemoryTypeBits::BackedByBuffer)) {
                fff |= vk::FormatFeatureFlagBits::eStorageTexelBuffer;
                if (type.Test(ImageMemoryTypeBits::ShaderAtomicAccess)) {
                    fff |= vk::FormatFeatureFlagBits::eStorageTexelBufferAtomic;
                }
            }
        }
        if (type.Test(ImageMemoryTypeBits::ColorAttachment)) {
            fff |= vk::FormatFeatureFlagBits::eColorAttachment | vk::FormatFeatureFlagBits::eColorAttachmentBlend;
        }
        if (type.Test(ImageMemoryTypeBits::DepthStencilAttachment)) {
            fff |= vk::FormatFeatureFlagBits::eDepthStencilAttachment;
        }
        return fff;
    }

    bool CheckImageFormatSupport(
        const Engine::Rhi::AllocatorState::ImageAllocationDescription &desc, const vk::ImageFormatProperties2 &ifp
    ) {
        const auto &max_extent = ifp.imageFormatProperties.maxExtent;
        if (desc.extent.width > max_extent.width || desc.extent.height > max_extent.height
            || desc.extent.depth > max_extent.depth) {
            SDL_LogError(
                SDL_LOG_CATEGORY_RENDER,
                "Image extent exceeded capability: %ux%ux%u > %ux%ux%u",
                desc.extent.width,
                desc.extent.height,
                desc.extent.depth,
                max_extent.width,
                max_extent.height,
                max_extent.depth
            );
            return false;
        }
        if (desc.miplevel > ifp.imageFormatProperties.maxMipLevels) {
            SDL_LogError(
                SDL_LOG_CATEGORY_RENDER,
                "Image miplevel exceeded capability: %u > %u",
                desc.miplevel,
                ifp.imageFormatProperties.maxMipLevels
            );
            return false;
        }
        if (desc.array_layers > ifp.imageFormatProperties.maxArrayLayers) {
            SDL_LogError(
                SDL_LOG_CATEGORY_RENDER,
                "Image array layer exceeded capability: %u > %u",
                desc.array_layers,
                ifp.imageFormatProperties.maxArrayLayers
            );
            return false;
        }
        if (!(GetVkSampleCount(desc.samples) & ifp.imageFormatProperties.sampleCounts)) {
            SDL_LogError(
                SDL_LOG_CATEGORY_RENDER, "Requested multisample not supported: %u", static_cast<uint32_t>(desc.samples)
            );
            return false;
        }
        return true;
    }
} // namespace

namespace Engine::Rhi {
    struct AllocatorState::impl {
        VmaAllocator m_allocator{};

        /// @brief Tracker that receives retired buffer allocations, or null.
        EpochTracker *m_retire_sink{nullptr};

        /// @brief Host-write slots, so a submission can flush mapped memory a caller did not.
        mutable std::vector<std::shared_ptr<BufferAllocation *>> host_write_slots;

        std::unordered_map<vk::Format, vk::FormatProperties2> m_format_properties{};
        std::unordered_map<vk::PhysicalDeviceImageFormatInfo2, vk::ImageFormatProperties2> m_image_format_properties{};

        static const std::tuple<vk::BufferUsageFlags, VmaAllocationCreateFlags, VmaMemoryUsage> GetBufferFlags(
            BufferType type
        ) {
            vk::BufferUsageFlags buf{};
            VmaAllocationCreateFlags vacf{};

            if (type.Test(BufferTypeBits::CopyFrom)) buf |= vk::BufferUsageFlagBits::eTransferSrc;
            if (type.Test(BufferTypeBits::CopyTo)) buf |= vk::BufferUsageFlagBits::eTransferDst;
            if (type.Test(BufferTypeBits::ShaderReadOnly)) {
                buf |= vk::BufferUsageFlagBits::eUniformBuffer;
                if (type.Test(BufferTypeBits::ImagelikeAccess)) {
                    buf |= vk::BufferUsageFlagBits::eUniformTexelBuffer;
                }
            }
            if (type.Test(BufferTypeBits::ShaderWrite)) {
                buf |= vk::BufferUsageFlagBits::eStorageBuffer;
                if (type.Test(BufferTypeBits::ImagelikeAccess)) {
                    buf |= vk::BufferUsageFlagBits::eStorageTexelBuffer;
                }
            }
            if (type.Test(BufferTypeBits::Index)) buf |= vk::BufferUsageFlagBits::eIndexBuffer;
            if (type.Test(BufferTypeBits::Vertex)) buf |= vk::BufferUsageFlagBits::eVertexBuffer;
            if (type.Test(BufferTypeBits::IndirectDrawCommand)) buf |= vk::BufferUsageFlagBits::eIndirectBuffer;

            if (type.Test(BufferTypeBits::HostRandomAccess))
                vacf |= VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
            if (type.Test(BufferTypeBits::HostSequentialAccess))
                vacf |= VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;

            return std::make_tuple(buf, vacf, VMA_MEMORY_USAGE_AUTO);
        }

        const auto &UpdateFormatSupportInfo(vk::PhysicalDevice dev, vk::Format format) {
            auto image_prop_itr = m_format_properties.find(format);
            if (image_prop_itr == m_format_properties.end()) {
                auto fp = dev.getFormatProperties2(format);
                image_prop_itr = m_format_properties.insert(std::make_pair(format, fp)).first;
                SDL_LogDebug(
                    SDL_LOG_CATEGORY_RENDER,
                    "%s",
                    std::format(
                        R"(Querying format capability for {}:
    Linear tiling:  {}
    Optimal tiling: {}
    Buffer:         {}
)",
                        to_string(format),
                        to_string(image_prop_itr->second.formatProperties.linearTilingFeatures),
                        to_string(image_prop_itr->second.formatProperties.optimalTilingFeatures),
                        to_string(image_prop_itr->second.formatProperties.bufferFeatures)
                    )
                        .c_str()
                );
            }
            return image_prop_itr->second;
        }

        const auto &UpdateImageFormatSupportInfo(
            vk::PhysicalDevice dev,
            vk::Format format,
            vk::ImageType dimension,
            vk::ImageTiling,
            vk::ImageUsageFlags iusage
        ) {
            auto pdifi = vk::PhysicalDeviceImageFormatInfo2{format, dimension, vk::ImageTiling::eOptimal, iusage, {}};
            auto image_format_prop_itr = m_image_format_properties.find(pdifi);
            if (image_format_prop_itr == m_image_format_properties.end()) {
                auto ifp = dev.getImageFormatProperties2(pdifi);
                image_format_prop_itr = m_image_format_properties.insert(std::make_pair(pdifi, ifp)).first;
                SDL_LogDebug(
                    SDL_LOG_CATEGORY_RENDER,
                    "%s",
                    std::format(
                        R"(Querying image capability for {}:
    Max extent:         {}x{}x{}
    Max mipmap:         {}
    Max array layers:   {}
    Samples:            {}
)",
                        to_string(format),
                        image_format_prop_itr->second.imageFormatProperties.maxExtent.width,
                        image_format_prop_itr->second.imageFormatProperties.maxExtent.height,
                        image_format_prop_itr->second.imageFormatProperties.maxExtent.depth,
                        image_format_prop_itr->second.imageFormatProperties.maxMipLevels,
                        image_format_prop_itr->second.imageFormatProperties.maxArrayLayers,
                        to_string(image_format_prop_itr->second.imageFormatProperties.sampleCounts)
                    )
                        .c_str()
                );
            }

            return image_format_prop_itr->second;
        }

        /**
         * @brief Query whether an image format supports given use cases.
         *
         * @return The first term is an integer indicating support:
         * negative if fully supported only in linear tiling,
         * zero if not supported at all, or only partially supported in all tilings,
         * positive if fully supported in optimal tiling.
         * The second item of the pair returns supported features.
         */
        std::pair<int, vk::FormatFeatureFlags> QueryFormatSupport(
            vk::PhysicalDevice dev, vk::Format format, ImageMemoryType type
        ) {
            const auto &s = UpdateFormatSupportInfo(dev, format);
            if (!(~s.formatProperties.optimalTilingFeatures & GetFormatFeatures(type))) {
                return std::make_pair(1, s.formatProperties.optimalTilingFeatures);
            }
            if (!(~s.formatProperties.linearTilingFeatures & GetFormatFeatures(type))) {
                return std::make_pair(-1, s.formatProperties.optimalTilingFeatures);
            }
            return std::make_pair(0, s.formatProperties.optimalTilingFeatures);
        }
    };

    AllocatorState::AllocatorState(DeviceInterface &device_interface) :
        pimpl(std::make_unique<impl>()), m_device_interface(&device_interface) {
        VmaAllocatorCreateInfo info{};
        info.device = ToVulkanDevice(m_device_interface->GetDevice());
        info.physicalDevice = ToVulkanPhysicalDevice(m_device_interface->GetPhysicalDevice());
        info.instance = ToVulkanInstance(m_device_interface->GetInstance());
        info.vulkanApiVersion = vk::ApiVersion13;

        vmaCreateAllocator(&info, &pimpl->m_allocator);
        assert(pimpl->m_allocator && "Failed to create allocator.");
    }
    AllocatorState::~AllocatorState() {
        if (pimpl) vmaDestroyAllocator(pimpl->m_allocator);
    }
    AllocatorState::AllocatorState(AllocatorState &&) noexcept = default;

    size_t AllocatorState::GetLiveAllocationCount() const noexcept {
        VmaTotalStatistics stats{};
        vmaCalculateStatistics(pimpl->m_allocator, &stats);
        return stats.total.statistics.allocationCount;
    }

    size_t AllocatorState::GetLiveAllocationBytes() const noexcept {
        VmaTotalStatistics stats{};
        vmaCalculateStatistics(pimpl->m_allocator, &stats);
        return stats.total.statistics.allocationBytes;
    }

    void AllocatorState::SetRetireSink(EpochTracker *sink) noexcept {
        pimpl->m_retire_sink = sink;
    }

    EpochTracker *AllocatorState::GetRetireSink() const noexcept {
        return pimpl->m_retire_sink;
    }

    void AllocatorState::TrackHostWrites(BufferAllocation &allocation) const {
        auto slot = std::make_shared<BufferAllocation *>(&allocation);
        allocation.SetTrackSlot(slot);
        pimpl->host_write_slots.push_back(std::move(slot));
    }

    void AllocatorState::FlushPendingHostWrites() const {
        // Mapped memory is not necessarily coherent, so every live allocation that a caller could
        // have written is flushed. On coherent memory the flush is a no-op inside the driver.
        auto &slots = pimpl->host_write_slots;
        for (auto itr = slots.begin(); itr != slots.end();) {
            BufferAllocation *allocation = **itr;
            if (allocation == nullptr) {
                itr = slots.erase(itr);
                continue;
            }
            allocation->FlushMemory();
            ++itr;
        }
        return;
        // The rest of this function is the note that used to be here.
        // Every host write on this backend is either coherent or explicitly flushed by the caller;
        // there is no host copy a submission has to publish.
    }

    BufferAllocation AllocatorState::AllocateBuffer(BufferType type, size_t size, const std::string &name) const {
        assert(pimpl->m_allocator && "Allocated not initalized.");
        auto [busage, flags, musage] = pimpl->GetBufferFlags(type);

        VkBufferCreateInfo bcinfo{};
        bcinfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bcinfo.size = size;
        bcinfo.usage = static_cast<VkBufferUsageFlags>(busage);

        VmaAllocationCreateInfo ainfo = {};
        ainfo.flags = flags;
        ainfo.usage = musage;

        VkBuffer buffer{};
        VmaAllocation allocation{};

        VkResult result = vmaCreateBuffer(pimpl->m_allocator, &bcinfo, &ainfo, &buffer, &allocation, nullptr);
        vk::detail::resultCheck(vk::Result{result}, "Failed to create buffer.");
        assert(buffer != nullptr && allocation != nullptr);
        DEBUG_SET_NAME_TEMPLATE(ToVulkanDevice(m_device_interface->GetDevice()), static_cast<vk::Buffer>(buffer), name);
        return BufferAllocation(
            FromVulkan(vk::Buffer(buffer)), allocation, pimpl->m_allocator, type, pimpl->m_retire_sink
        );
    }

    std::unique_ptr<BufferAllocation> AllocatorState::AllocateBufferUnique(
        BufferType type, size_t size, const std::string &name
    ) const noexcept try {
        return std::make_unique<BufferAllocation>(AllocateBuffer(type, size, name));
    } catch (std::exception &e) {
        SDL_LogError(SDL_LOG_CATEGORY_RENDER, "%s", e.what());
        return nullptr;
    }

    std::unique_ptr<ImageAllocation> AllocatorState::AllocateImageUnique(
        const ImageAllocationDescription &desc, const std::string &name
    ) const noexcept try {
        return std::make_unique<ImageAllocation>(AllocateImage(desc, name));
    } catch (std::exception &e) {
        SDL_LogError(SDL_LOG_CATEGORY_RENDER, "%s", e.what());
        return nullptr;
    }

    bool AllocatorState::QueryFormatFeatures(ImageFormat format, FormatFeature feature) const noexcept {
        auto ret = pimpl->UpdateFormatSupportInfo(
            ToVulkanPhysicalDevice(m_device_interface->GetPhysicalDevice()), GetVkFormat(format)
        );
        return static_cast<bool>(
            vk::FormatFeatureFlags{ret.formatProperties.optimalTilingFeatures & GetVkFormatFeature(feature)}
        );
    }

    ImageAllocation AllocatorState::AllocateImage(
        const ImageAllocationDescription &desc, const std::string &name
    ) const {
        const auto [iusage, musage] = GetImageFlags(desc.type);
        auto fsupport = pimpl->QueryFormatSupport(
            ToVulkanPhysicalDevice(m_device_interface->GetPhysicalDevice()), GetVkFormat(desc.format), desc.type
        );
        if (fsupport.first <= 0) {
            SDL_LogError(
                SDL_LOG_CATEGORY_RENDER,
                "%s",
                std::format(
                    "Format {} does not support requested features. We requested: {} but only {} are supported.",
                    static_cast<uint32_t>(desc.format),
                    to_string(GetFormatFeatures(desc.type)),
                    to_string(fsupport.second)
                )
                    .c_str()
            );
            throw std::invalid_argument("Requested format does not support specified features.");
        }

        auto ifsupport = pimpl->UpdateImageFormatSupportInfo(
            ToVulkanPhysicalDevice(m_device_interface->GetPhysicalDevice()),
            GetVkFormat(desc.format),
            GetVkImageType(desc.dimension),
            vk::ImageTiling::eOptimal,
            iusage
        );
        if (!CheckImageFormatSupport(desc, ifsupport))
            throw std::invalid_argument("Requested size or multisample count unsupported.");

        vk::ImageCreateFlags icf{};
        if (desc.is_cube_map) icf |= vk::ImageCreateFlagBits::eCubeCompatible;
        vk::ImageCreateInfo iinfo{
            icf,
            GetVkImageType(desc.dimension),
            GetVkFormat(desc.format),
            GetVkExtent3D(desc.extent),
            desc.miplevel,
            desc.array_layers,
            GetVkSampleCount(desc.samples),
            vk::ImageTiling::eOptimal,
            iusage,
            vk::SharingMode::eExclusive,
            {},
            vk::ImageLayout::eUndefined,
            nullptr
        };

        VkImageCreateInfo iinfo2 = static_cast<VkImageCreateInfo>(iinfo);

        VmaAllocationCreateInfo ainfo{};
        ainfo.usage = musage;

        VkImage image;
        VmaAllocation allocation;
        vmaCreateImage(pimpl->m_allocator, &iinfo2, &ainfo, &image, &allocation, nullptr);
        DEBUG_SET_NAME_TEMPLATE(ToVulkanDevice(m_device_interface->GetDevice()), static_cast<vk::Image>(image), name);
        return ImageAllocation(FromVulkan(vk::Image(image)), allocation, pimpl->m_allocator, desc.type);
    }
} // namespace Engine::Rhi
