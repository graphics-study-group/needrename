#ifndef ENGINE_RHI_COMPUTEKERNEL_INCLUDED
#define ENGINE_RHI_COMPUTEKERNEL_INCLUDED

#include "Rhi/Command/CommandEncoder.h"
#include "Rhi/Device/BindingRef.h"
#include "Rhi/Pipeline/ShaderInterfaceDescription.h"
#include "Rhi/Texture/TextureSubresourceView.h"
#include "Rhi/rhi_export.h"

#include <cassert>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Engine::Rhi {
    class DeviceBuffer;
    class DeviceContext;
    class Texture;

    /** @brief Buffer range or texture view bound to a shader resource. */
    struct RHI_API ComputeKernelResource {
        enum class Kind : uint8_t {
            Buffer,
            Texture,
        };

        struct BufferEntry {
            /** @brief The buffer and its unique identity. */
            BufferRef ref{};
            size_t offset{0};
            size_t size{std::numeric_limits<size_t>::max()};
        };
        struct ImageEntry {
            /** @brief The image view and its unique identity. */
            ViewRef view{};
            /** @brief The sampler and its unique identity. */
            SamplerRef sampler{};
        };

        Kind kind{Kind::Buffer};
        union {
            BufferEntry buffer;
            ImageEntry image;
        };

        /** @brief Initialize an empty buffer binding. */
        ComputeKernelResource() : buffer{} {
        }

        /**
         * @brief Bind an entire buffer.
         *
         * @param buffer Buffer to bind.
         */
        ComputeKernelResource(const DeviceBuffer &buffer);

        /**
         * @brief Bind a buffer range.
         *
         * @param buffer Buffer to bind.
         * @param offset Byte offset.
         * @param size Range in bytes, defaulting to the remaining buffer.
         * @return A buffer binding.
         */
        static ComputeKernelResource Buffer(
            const DeviceBuffer &buffer, size_t offset = 0, size_t size = std::numeric_limits<size_t>::max()
        );

        /**
         * @brief Bind a texture view.
         *
         * @param texture Texture to bind.
         * @param range Subresources visible to the shader.
         * @return An image binding.
         */
        static ComputeKernelResource Image(
            Texture &texture, const TextureSubresourceRange &range = TextureSubresourceRange::GetFullRange()
        );
    };

    /**
     * @brief The name-to-resource dictionary a dispatch is invoked with.
     */
    using ComputeResourceDictionary = std::initializer_list<std::pair<std::string_view, ComputeKernelResource>>;
    /** @brief Borrowed shader bindings assembled at run time. */
    using ComputeResourceList = std::span<const std::pair<std::string_view, ComputeKernelResource>>;

    /**
     * @brief Compute pipeline with resources bound by reflected shader name.
     *
     * The caller synchronizes dispatches. Invalid resource bindings raise std::runtime_error.
     */
    class RHI_API ComputeKernel {
    public:
        ~ComputeKernel();

        ComputeKernel(const ComputeKernel &) = delete;
        ComputeKernel &operator=(const ComputeKernel &) = delete;

        /** @brief Get the name this kernel was created with. */
        const std::string &GetName() const noexcept;
        /** @brief Get the reflected size in bytes of the push-constant block (0 if none). */
        uint32_t GetPushConstantSize() const noexcept;
        /** @brief Get the compute pipeline. */
        PipelineHandle GetPipeline() const noexcept;
        /** @brief Get the pipeline layout. */
        PipelineLayoutHandle GetPipelineLayout() const noexcept;
        /** @brief Get the descriptor set layout the arena resolved for this kernel. */
        DescriptorSetLayoutHandle GetDescriptorSetLayout() const noexcept;

        /**
         * @brief Dispatch the kernel with an initializer list of resource bindings.
         *
         * @param encoder Command encoder.
         * @param resources Bindings keyed by shader name.
         * @param group_count_x Workgroups along X.
         * @param group_count_y Workgroups along Y.
         * @param group_count_z Workgroups along Z.
         */
        void Dispatch(
            CommandEncoder &encoder,
            ComputeResourceDictionary resources,
            uint32_t group_count_x,
            uint32_t group_count_y,
            uint32_t group_count_z
        ) const {
            this->Dispatch(
                encoder,
                ComputeResourceList{resources.begin(), resources.size()},
                group_count_x,
                group_count_y,
                group_count_z
            );
        }

        /**
         * @brief Dispatch the kernel with a runtime list of resource bindings.
         *
         * @param encoder Command encoder.
         * @param resources Bindings keyed by shader name.
         * @param group_count_x Workgroups along X.
         * @param group_count_y Workgroups along Y.
         * @param group_count_z Workgroups along Z.
         */
        void Dispatch(
            CommandEncoder &encoder,
            ComputeResourceList resources,
            uint32_t group_count_x,
            uint32_t group_count_y,
            uint32_t group_count_z
        ) const;

        /**
         * @brief Dispatch the kernel with push constants.
         *
         * @param encoder Command encoder.
         * @param resources Bindings keyed by shader name.
         * @param group_count_x Workgroups along X.
         * @param group_count_y Workgroups along Y.
         * @param group_count_z Workgroups along Z.
         * @param push Push constants for this dispatch.
         */
        template <typename T>
        void Dispatch(
            CommandEncoder &encoder,
            ComputeResourceDictionary resources,
            uint32_t group_count_x,
            uint32_t group_count_y,
            uint32_t group_count_z,
            const T &push
        ) const {
            static_assert(sizeof(T) % 4 == 0, "Push constant size must be a multiple of 4 bytes.");
            assert(sizeof(T) <= GetPushConstantSize() && "Push constant value exceeds the reflected block size.");
            DispatchAndRecord(encoder, resources, group_count_x, group_count_y, group_count_z, &push, sizeof(T));
        }

    private:
        friend class ComputeKernelCache;
        friend class DeviceContext;

        explicit ComputeKernel(DeviceContext &device_context);

        void Create(const std::vector<uint32_t> &spirv_code, std::string_view name);

        void CreateFromModule(
            ShaderModuleHandle module, const ShaderInterfaceDescription &description, std::string_view name
        );

        void DispatchAndRecord(
            CommandEncoder &encoder,
            ComputeResourceList resources,
            uint32_t group_count_x,
            uint32_t group_count_y,
            uint32_t group_count_z,
            const void *push,
            size_t push_size
        ) const;

        struct impl;
        std::unique_ptr<impl> pimpl;
    };

    /**
     * @brief Owns one compute kernel per module identity on a device.
     *
     * Use a stable shader GUID or path as the cache key. The first request creates the kernel.
     */
    class RHI_API ComputeKernelCache {
    public:
        explicit ComputeKernelCache(DeviceContext &device_context);
        ~ComputeKernelCache();

        ComputeKernelCache(const ComputeKernelCache &) = delete;
        ComputeKernelCache &operator=(const ComputeKernelCache &) = delete;

        /**
         * @brief Look up a cached kernel.
         *
         * @param module_id Shader module identity.
         * @return The cached kernel or nullptr.
         */
        ComputeKernel *Find(std::string_view module_id) noexcept;

        /**
         * @brief Get or create a kernel from SPIR-V.
         *
         * @param module_id Stable shader module identity.
         * @param spirv_code SPIR-V words for creation.
         * @param debug_name Optional debug label.
         * @return The device-owned kernel.
         */
        ComputeKernel &Request(
            std::string_view module_id, const std::vector<uint32_t> &spirv_code, std::string_view debug_name = {}
        );

        /**
         * @brief Get or create a kernel from a compiled shader module.
         *
         * @param module_id Stable shader module identity.
         * @param module Compiled shader.
         * @param description Shader interface.
         * @param debug_name Optional debug label.
         * @return The device-owned kernel.
         */
        ComputeKernel &RequestFromModule(
            std::string_view module_id,
            ShaderModuleHandle module,
            const ShaderInterfaceDescription &description,
            std::string_view debug_name = {}
        );

        /** @brief Get the number of distinct kernels the cache holds. */
        size_t GetKernelCount() const noexcept;

    private:
        struct impl;
        std::unique_ptr<impl> pimpl;
    };
} // namespace Engine::Rhi

#endif // ENGINE_RHI_COMPUTEKERNEL_INCLUDED
