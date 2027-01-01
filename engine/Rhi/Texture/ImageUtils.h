#ifndef ENGINE_RHI_IMAGEUTILS_INCLUDED
#define ENGINE_RHI_IMAGEUTILS_INCLUDED

#include "Rhi/Device/MemoryTypes.h"
#include "Rhi/Pipeline/PipelineEnums.h"
#include <AnnoRefl/macros.h>

#include <cstdint>

namespace Engine::Rhi {
    /**
     * @brief Utility for image operations
     */
    /**
     * @brief Available formats for images.
     *
     * Not all image formats supports all operations. For example, SRGB
     * images in general does not support storage (UAV) operation. Use
     * `Engine::Rhi::AllocatorState::QueryFormatFeatures()`
     * to determine whether your use case is supported.
     */
    enum class REFL_SER_CLASS() ImageFormat {
        /// Undefined image format.
        UNDEFINED,
        /// R8-G8-B8-A8 image as signed normalized real numbers.
        R8G8B8A8SNorm,
        /// R8-G8-B8-A8 image as unsigned normalized real numbers.
        R8G8B8A8UNorm,
        /// R8-G8-B8-A8 image in sRGB space.
        /// Unordered access on this type of image is rarely supported.
        R8G8B8A8SRGB,
        /// 32-bit packed float for HDR rendering.
        /// In Vulkan, it is actually B10-G11-R11.
        R11G11B10UFloat,
        /// R32-G32-B32-A32 image as single precision floating points.
        R32G32B32A32SFloat,
        /// 32 bit floating point depth buffer.
        D32SFLOAT,
        /// R32 image as a single precision floating point.
        R32SFloat,
        /// R32-G32 image as single precision floating points.
        R32G32SFloat,
        /// R32-G32-B32 image as single precision floating points.
        R32G32B32SFloat,
        /// R32 image as an unsigned integer.
        R32UInt,
        /// R16-G16 image as unsigned integers.
        R16G16UInt,
        /// R8-G8-B8-A8 image as unsigned integers.
        R8G8B8A8UInt,
        /// B8-G8-R8-A8 image as unsigned normalized real numbers.
        B8G8R8A8UNorm,
        /// B8-G8-R8-A8 image in sRGB space.
        B8G8R8A8SRGB,
        /// R8-G8-B8 image as unsigned normalized real numbers.
        R8G8B8UNorm,
        /// R8-G8-B8 image in sRGB space.
        R8G8B8SRGB,
        D24UNormS8UInt,
        D32SFloatS8UInt,
    };

    /// @brief Description of a texture
    struct TextureDesc {
        /// An integer between 1 and 3 for dimension.
        uint32_t dimensions;
        /// Integers at least 1 for width in pixel.
        uint32_t width;
        /// Integers at least 1 for height in pixel.
        uint32_t height;
        /// Integers at least 1 for depth in pixel.
        uint32_t depth;
        /// Format of this image
        ImageFormat format;
        /// Allowed memory access on this image.
        ImageMemoryType memory_type;
        /// @brief Mipmap levels of the texture.
        /// Use zero to automatically determine mipmap levels
        /// by `max(log(width), log(height), log(depth))`
        uint32_t mipmap_levels;
        /// @brief Array layers of the texture.
        uint32_t array_layers;
        /// @brief Whether the texture is a cubemap.
        bool is_cube_map;
    };

    /// @brief Description of a sampler.
    struct SamplerDesc {
        /**
         * @brief Address mode of the sampler.
         *
         * If clamp to border is enabled for one texture coordinate,
         * then all coordinate that clamp to border
         * must clamp to the same border color.
         */
        enum class REFL_SER_CLASS() AddressMode : uint8_t {
            Repeat,
            MirroredRepeat,
            ClampToEdge,
            ClampToBorder_TransparentBlack, ///< Clamp to [0.0, 0.0, 0.0, 0.0]
            ClampToBorder_OpaqueBlack,      ///< Clamp to [0.0, 0.0, 0.0, 1.0]
            ClampToBorder_OpaqueWhite       ///< Clamp to [1.0, 1.0, 1.0, 1.0]
        };

        /**
         * @brief Filter mode of the sampler.
         */
        enum class REFL_SER_CLASS() FilterMode : uint8_t {
            Point,
            Linear
        };

        /// @brief Comparator for depth sampling
        using DepthComparator = Rhi::DSComparator;

        /// Filter mode if the texel is minified.
        FilterMode min_filter{FilterMode::Point};
        /// Filter mode if the texel is magnified.
        FilterMode max_filter{FilterMode::Point};
        /// Filter mode between mipmap levels.
        FilterMode mipmap_filter{FilterMode::Point};

        /// Address mode on u (width) axis
        AddressMode u_address{AddressMode::Repeat};
        /// Address mode on v (height) axis
        AddressMode v_address{AddressMode::Repeat};
        /// Address mode on w (depth) axis
        AddressMode w_address{AddressMode::Repeat};

        /// Bias and clamps on LoD (mipmaps).
        float bias_lod{0.0f}, min_lod{0.0f}, max_lod{0.0f};

        /// Anisotropy value clamp.
        /// Use any value less than 1.0 to disable anisotropic filtering.
        float max_anisotropy{0.0f};

        /**
         * @brief Comparator used for depth comparison.
         *
         * Depth comparison is enabled only if this enum is set to other
         * values than `Always`. It is pertient to the sampling only if
         * SPIR-V inst `OpImage*Dref*` (e.g. via GLSL `samplerXShadow` type)
         * is used in the shader.
         */
        DepthComparator comparator{DepthComparator::Always};

        /// Default elementwise equality operator
        bool operator==(const SamplerDesc &) const = default;
    };
    /// @brief Whether ktx can transcode this format to Basis.
    constexpr bool CanCompressToBasis(ImageFormat format) {
        return format == ImageFormat::R8G8B8A8UNorm || format == ImageFormat::R8G8B8A8SRGB;
    }

    /**
     * @brief The VkFormat number of a format, for APIs that speak Vulkan's numbering.
     *
     * libktx identifies a texture by a `vkFormat` field because that is the vocabulary its
     * container uses. The numbers are the specification's, not this backend's: nothing here
     * creates a Vulkan image, and the only consumer is the ktx asset loaders.
     */
    constexpr uint32_t GetVkFormatValue(ImageFormat format) {
        switch (format) {
        case ImageFormat::R8G8B8A8UNorm:
            return 37; // VK_FORMAT_R8G8B8A8_UNORM
        case ImageFormat::R8G8B8A8SNorm:
            return 38; // VK_FORMAT_R8G8B8A8_SNORM
        case ImageFormat::R8G8B8A8SRGB:
            return 43; // VK_FORMAT_R8G8B8A8_SRGB
        case ImageFormat::B8G8R8A8UNorm:
            return 44; // VK_FORMAT_B8G8R8A8_UNORM
        case ImageFormat::B8G8R8A8SRGB:
            return 50; // VK_FORMAT_B8G8R8A8_SRGB
        case ImageFormat::R32SFloat:
            return 100; // VK_FORMAT_R32_SFLOAT
        case ImageFormat::R32G32SFloat:
            return 103; // VK_FORMAT_R32G32_SFLOAT
        case ImageFormat::R32G32B32A32SFloat:
            return 109; // VK_FORMAT_R32G32B32A32_SFLOAT
        case ImageFormat::D24UNormS8UInt:
            return 129;
        case ImageFormat::D32SFloatS8UInt:
            return 130;
        case ImageFormat::D32SFLOAT:
            return 126; // VK_FORMAT_D32_SFLOAT
        default:
            return 0; // VK_FORMAT_UNDEFINED
        }
    }
} // namespace Engine::Rhi

namespace Engine::Rhi {
    /**
     * @brief Bytes one texel of a format occupies.
     *
     * The table lived in the Vulkan backend, which was the only place that needed it
     * until a second backend wanted the same answer. It has nothing to do with a
     * graphics API: it is the format's own definition.
     *
     * A format missing from the table returns zero, which is what a caller multiplying
     * by it will notice immediately. `R32G32B32SFloat` is worth a note: a three-
     * component 32-bit format has no equivalent in the standard WebGPU list, so the
     * table states its size while the format mapping reports it as unsupported.
     */
    constexpr uint16_t GetPixelSize(ImageFormat format) {
        switch (format) {
        case ImageFormat::R8G8B8A8SNorm:
        case ImageFormat::R8G8B8A8UNorm:
        case ImageFormat::R8G8B8A8SRGB:
        case ImageFormat::R8G8B8A8UInt:
        case ImageFormat::B8G8R8A8UNorm:
        case ImageFormat::B8G8R8A8SRGB:
        case ImageFormat::R11G11B10UFloat:
        case ImageFormat::R32SFloat:
        case ImageFormat::R32UInt:
        case ImageFormat::D32SFloatS8UInt:
            return 8;
        case ImageFormat::D24UNormS8UInt:
        case ImageFormat::D32SFLOAT:
            return 4;
        case ImageFormat::R16G16UInt:
            return 4;
        case ImageFormat::R32G32SFloat:
            return 8;
        case ImageFormat::R32G32B32SFloat:
            return 12;
        case ImageFormat::R32G32B32A32SFloat:
            return 16;
        default:
            return 0;
        }
    }

    /// @brief Whether a format carries a stencil aspect.
    ///
    /// It lived in the Vulkan image utilities while Vulkan was the only backend that had to
    /// pick an aspect for a transition. It is a property of the format, and the render graph
    /// asks it on both backends.
    constexpr bool HasStencilAspect(ImageFormat format) noexcept {
        return format == ImageFormat::D24UNormS8UInt || format == ImageFormat::D32SFloatS8UInt;
    }

    constexpr bool HasDepthAspect(ImageFormat format) {
        return format == ImageFormat::D32SFLOAT || HasStencilAspect(format);
    }
} // namespace Engine::Rhi
#endif // ENGINE_RHI_IMAGEUTILS_INCLUDED
