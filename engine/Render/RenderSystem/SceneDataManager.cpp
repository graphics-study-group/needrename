#include "SceneDataManager.h"

#include "Render/Resource/MaterialInstanceManager.h"
#include "Render/Resource/RenderResourceHandle.h"
#include "Render/Shadow/ShadowCascadeFit.h"
#include "Rhi/Buffer/ComputeBuffer.h"
#include "Rhi/Device/DeviceContext.h"
#include "Rhi/Resource/DescriptorArena.h"
#include <Rhi/Buffer/IndexedBuffer.h>

#include "Render/Shadow/PointShadowViews.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <fstream>
#include <glm.hpp>
#include <span>
#include <string>
#include <vector>

namespace {
    /// Smallest shadow distance accepted from a light component.
    constexpr float MIN_SHADOW_DISTANCE = 1e-3f;
} // namespace

namespace Engine::RenderSystemState {
    struct SceneDataManager::impl {
        /// @brief The seam, for anything that is not a raw Vulkan call.
        Rhi::DeviceContext *device_context{nullptr};

        struct Scene {
            /// One light's cascade count, padded to the std140 array stride of a
            /// scalar array so that it matches `interface.glsl`.
            struct alignas(16) CascadeCountSlot {
                uint32_t count{0};
                uint32_t padding[3]{0};
            };

            struct ShadowCastingLightUniformBuffer {
                /// Light source in world coordinate, could be position or direction.
                /// The last component is unused.
                alignas(16) glm::vec4 light_source[MAX_SHADOW_CASTING_LIGHTS];

                /// Light color in linear RGB multiplied by its strength.
                /// The last component is unused.
                alignas(16) glm::vec4 light_color[MAX_SHADOW_CASTING_LIGHTS];

                /// Light matrices used in shadow mapping.
                /// Precaculated projection * view matrices, flattened so that the
                /// cascade `c` of light `l` lives at `l * MAX_SHADOW_CASCADES + c`.
                alignas(16) glm::mat4 light_matrices[MAX_SHADOW_CASTING_LIGHTS * MAX_SHADOW_CASCADES];

                /// Cascade end distances along the camera's view axis. The
                /// component at `c + 1` holds the end of cascade `c`, so the last
                /// used component is the light's effective shadow distance.
                alignas(16) glm::vec4 cascade_splits[MAX_SHADOW_CASTING_LIGHTS];

                /// Number of valid cascades of each light; 0 means the light has no
                /// fitted cascades and is rendered without dynamic shadows.
                alignas(16) CascadeCountSlot light_cascade_count[MAX_SHADOW_CASTING_LIGHTS];

                /// Scale and bias from a light space clip position to shadow map
                /// coordinates. The y scale is the backend's framebuffer convention,
                /// which is what keeps a sampled row on the row the shadow pass
                /// rasterised the point into.
                alignas(16) glm::vec4 shadow_uv_scale_bias[MAX_SHADOW_CASTING_LIGHTS];
            };

            // The uniform block is consumed as std140 in `interface.glsl`, so the
            // host-side layout must agree with it exactly.
            static_assert(
                sizeof(ShadowCastingLightUniformBuffer) == 336,
                "ShadowCastingLightUniformBuffer must match the std140 layout of LightAttributeStruct"
            );
            static_assert(
                offsetof(ShadowCastingLightUniformBuffer, light_color) == 16
                    && offsetof(ShadowCastingLightUniformBuffer, light_matrices) == 32
                    && offsetof(ShadowCastingLightUniformBuffer, cascade_splits) == 288
                    && offsetof(ShadowCastingLightUniformBuffer, light_cascade_count) == 304
                    && offsetof(ShadowCastingLightUniformBuffer, shadow_uv_scale_bias) == 320,
                "ShadowCastingLightUniformBuffer member offsets must match std140"
            );

            struct NonShadowCastingLightUniformBuffer {
                /// Light source in world coordinate, could be position or direction.
                /// The last component is unused.
                alignas(16) glm::vec4 light_source[MAX_NON_SHADOW_CASTING_LIGHTS];

                /// Light color in linear RGB multiplied by its strength.
                /// The last component is unused.
                alignas(16) glm::vec4 light_color[MAX_NON_SHADOW_CASTING_LIGHTS];
            };

            struct LightUniformBuffer {
                uint32_t shadow_casting_light_count;
                uint32_t non_shadow_casting_light_count;
                ShadowCastingLightUniformBuffer shadow_casting;
                NonShadowCastingLightUniformBuffer non_shadow_casting;
                alignas(16) glm::vec4 point_params[MAX_NON_SHADOW_CASTING_LIGHTS]{};
                alignas(16) glm::mat4 point_vp[POINT_LAYERS]{};
                alignas(16) glm::vec4 point_uv_scale_bias{ShadowUvScaleBias()};
            };

            static_assert(
                sizeof(LightUniformBuffer) == 2672 && offsetof(LightUniformBuffer, point_params) == 864
                    && offsetof(LightUniformBuffer, point_vp) == 1120
                    && offsetof(LightUniformBuffer, point_uv_scale_bias) == 2656
                    && offsetof(LightUniformBuffer, shadow_casting) == 16
                    && offsetof(LightUniformBuffer, non_shadow_casting) == 352,
                "LightUniformBuffer must match the std140 layout of PerSceneUniform"
            );

            // Light data
            LightUniformBuffer light_front_buffer{};
            std::array<AdditionalLight, MAX_NON_SHADOW_CASTING_LIGHTS> additional{};
            uint32_t point_count{};
            std::unique_ptr<Rhi::IndexedBuffer> light_back_buffer{};
            std::array<std::weak_ptr<void>, MAX_SHADOW_CASTING_LIGHTS + MAX_NON_SHADOW_CASTING_LIGHTS>
                bound_light_components{};
            /// One shadow map array texture per budgeted slot, allocated once and
            /// never replaced. Render graphs only borrow these.
            std::array<std::unique_ptr<RenderTargetTexture>, MAX_SHADOW_CASTING_LIGHTS> shadow_maps{};
            std::shared_ptr<RenderTargetTexture> default_light_map;

            // Scene data
            Rhi::DescriptorSetLayoutRef scene_descriptor_set_layout{};
            Rhi::PipelineLayoutHandle scene_common_pipeline_layout{};
            std::array<Rhi::DescriptorSetHandle, FrameManager::FRAMES_IN_FLIGHT> scene_descriptor_sets{};
            std::array<decltype(scene_descriptor_sets), 3> alternate_sets{};
            std::unique_ptr<RenderTargetTexture> point_map, point_fallback;
            auto &Sets(uint32_t mask) {
                return mask == 3 ? scene_descriptor_sets : alternate_sets[mask];
            }
            /// Whether the frame is recording a pass that writes a shadow map.
            bool shadow_pass_active{false};

            // The layout description, kept alive so the arena can allocate the
            // per-in-flight sets against the same cached layout object.
            Rhi::DescriptorSetLayout descriptor_bindings{};
            std::array<Rhi::SamplerHandle, MAX_SHADOW_CASTING_LIGHTS> immutable_samplers{};

            // Model matrices storage buffer (owned here; for physics-driven objects)
            std::unique_ptr<Rhi::ComputeBuffer> model_matrices_buffer{};
            /// @brief The seam, for the descriptor writes below.
            Rhi::DeviceContext *device_context{nullptr};

            void Create(RenderSystem &system) {
                auto &allocator = system.GetAllocatorState();
                auto &arena = system.GetDeviceContext().GetDescriptorArena();
                device_context = &system.GetDeviceContext();

                // The UBO is written every frame, so the clip space convention the shadow
                // sampling depends on is set once here rather than per light.
                for (auto &transform : light_front_buffer.shadow_casting.shadow_uv_scale_bias) {
                    transform = ShadowUvScaleBias();
                }

                // Create decriptor set layout
                {

                    // Set up immutable samplers for shadow maps
                    std::fill(
                        immutable_samplers.begin(),
                        immutable_samplers.end(),
                        system.GetIRCache().GetSampler(
                            Rhi::SamplerDesc{
                                .min_filter = Rhi::SamplerDesc::FilterMode::Linear,
                                .max_filter = Rhi::SamplerDesc::FilterMode::Linear,
                                .mipmap_filter = Rhi::SamplerDesc::FilterMode::Point,
                                .u_address = Rhi::SamplerDesc::AddressMode::ClampToBorder_OpaqueWhite,
                                .v_address = Rhi::SamplerDesc::AddressMode::ClampToBorder_OpaqueWhite,
                                .w_address = Rhi::SamplerDesc::AddressMode::ClampToBorder_OpaqueWhite,
                                .comparator = Rhi::DSComparator::Less
                            }
                        )
                    );
                    descriptor_bindings = Rhi::DescriptorSetLayout{
                        Rhi::DescriptorBinding{0, Rhi::DescriptorType::UniformBuffer, 1},
                        Rhi::DescriptorBinding{
                            .binding = 1,
                            .type = Rhi::DescriptorType::CombinedImageSampler,
                            .count = MAX_SHADOW_CASTING_LIGHTS,
                            .immutable_sampler = immutable_samplers[0],
                            // A shadow map is a depth array: a backend that states the binding
                            // kind has to say so, or the shader's depth-comparison sampler is
                            // bound against a colour texture declaration.
                            .sample_type = Rhi::TextureSampleType::Depth,
                            .view_dimension = Rhi::TextureViewDimension::D2Array
                        },
                        // 2 is the sampler the split rule gives binding 1, so the buffer follows.
                        // The shader declares it `readonly buffer`, so the layout says the same:
                        // a writable storage binding is not legal in the vertex stage without an
                        // optional feature, and the skybox and lit shaders both read it there.
                        Rhi::DescriptorBinding{
                            .binding = 3,
                            .type = Rhi::DescriptorType::StorageBuffer,
                            .count = 1,
                            .storage_read_only = true
                        },
                        Rhi::DescriptorBinding{
                            .binding = 4,
                            .type = Rhi::DescriptorType::CombinedImageSampler,
                            .count = 1,
                            .immutable_sampler = immutable_samplers[0],
                            .sample_type = Rhi::TextureSampleType::Depth,
                            .view_dimension = Rhi::TextureViewDimension::D2Array
                        }
                    };
                }
                scene_descriptor_set_layout = arena.ResolveLayout(descriptor_bindings, "Scene Descriptor Set Layout");

                // Create common pipeline layout
                {
                    const Rhi::PipelineLayoutDescription scene_pipeline_description{
                        {scene_descriptor_set_layout.handle}, {{0, RendererManager::GetPushConstantBlockSize(), false}}
                    };
                    scene_common_pipeline_layout = system.GetIRCache().GetPipelineLayout(
                        scene_pipeline_description, "Scene Common Pipeline Layout"
                    );
                }

                // The arena owns the pool; these sets live until it is destroyed.
                // Their contents change per frame, in place, so the caller carries
                // the obligation not to rewrite one while a command buffer that
                // binds it may still be executing — which the per-in-flight fence
                // FrameManager waits before resetting a slot's command buffer
                // already establishes.
#if defined(ENGINE_RHI_BACKEND_VULKAN)
                for (uint32_t i = 0; i < scene_descriptor_sets.size(); i++) {
                    for (uint32_t mask = 0; mask < 4; ++mask)
                        Sets(mask)[i] =
                            arena.AcquireRawSet(scene_descriptor_set_layout, std::format("Desc Set - Scene FIF {}", i));
                }
#endif // ENGINE_RHI_BACKEND_VULKAN
                // Allocate the back buffer for lights.
                light_back_buffer = Rhi::IndexedBuffer::CreateUnique(
                    allocator,
                    {Rhi::BufferTypeBits::HostAccessibleUniform},
                    sizeof(pimpl->scene.light_front_buffer),
                    system.GetDeviceInterface().QueryLimit(
                        Rhi::DeviceInterface::PhysicalDeviceLimitInteger::UniformBufferOffsetAlignment
                    ),
                    scene_descriptor_sets.size(),
                    "Scene Light Uniform Buffer"
                );
                assert(light_back_buffer);

                // Create the model matrices buffer
                model_matrices_buffer = Rhi::ComputeBuffer::CreateUnique(
                    allocator,
                    MAX_MODEL_MATRICES * sizeof(glm::mat4),
                    false, // No CPU access needed; content arrives via staging
                    false, // Not used as uniform buffer
                    false, // Not used as vertex buffer
                    false, // Not used as indirect draw buffer
                    "Scene Model Matrices Buffer"
                );
                assert(model_matrices_buffer);

                // Initialize it to identity matrices
                {
                    std::vector<glm::mat4> identity(MAX_MODEL_MATRICES, glm::mat4{1.0f});
                    auto &submission_helper = system.GetFrameManager().GetSubmissionHelper();
                    submission_helper.EnqueueBufferSubmission(
                        *model_matrices_buffer, std::as_bytes(std::span{identity})
                    );
                    submission_helper.ExecuteSubmissionImmediately();
                }

                // Prepare default depth map. It is an array texture with the same
                // layer count and format as a real shadow map, so that every view
                // bound to the shadow map binding has the same type.
                default_light_map = RenderTargetTexture::CreateUnique(
                    system.GetDeviceContext(),
                    RenderTargetTexture::RenderTargetTextureDesc{
                        .dimensions = 2,
                        .width = 16, .height = 16, .depth = 1,
                        .mipmap_levels = 1, .array_layers = MAX_SHADOW_CASCADES,
                        .format = RenderTargetTexture::RTTFormat::D32SFLOAT,
                        .multisample = 1,
                        .is_cube_map = false
                    },
                    Rhi::Texture::SamplerDesc{

                    },
                    "Default shadowmap"
                );
                system.GetFrameManager().GetSubmissionHelper().EnqueueTextureClear(*default_light_map, 1.0f);

                // Allocate the shadow map storage up front: every slot the budget
                // allows gets its array texture now, so that whether a shadow map
                // exists depends only on the compile-time budget and never on the
                // scene's lights, the command queue, or when a graph is built.
                for (uint32_t slot = 0; slot < shadow_maps.size(); slot++) {
                    shadow_maps[slot] = RenderTargetTexture::CreateUnique(
                        system.GetDeviceContext(),
                        RenderTargetTexture::RenderTargetTextureDesc{
                            .dimensions = 2,
                            .width = SHADOWMAP_SIZE,
                            .height = SHADOWMAP_SIZE,
                            .depth = 1,
                            .mipmap_levels = 1,
                            .array_layers = MAX_SHADOW_CASCADES,
                            .format = RenderTargetTexture::RTTFormat::D32SFLOAT,
                            .multisample = 1,
                            .is_cube_map = false
                        },
                        Rhi::Texture::SamplerDesc{},
                        "Shadow Map " + std::to_string(slot)
                    );
                    assert(shadow_maps[slot] && "Shadow map storage must exist for every budgeted slot.");
                }

                auto make_point_map = [&](uint32_t size, const char *name) {
                    return RenderTargetTexture::CreateUnique(
                        system.GetDeviceContext(),
                        RenderTargetTexture::RenderTargetTextureDesc{
                            .dimensions = 2,
                            .width = size,
                            .height = size,
                            .depth = 1,
                            .mipmap_levels = 1,
                            .array_layers = POINT_LAYERS,
                            .format = RenderTargetTexture::RTTFormat::D32SFLOAT,
                            .multisample = 1,
                            .is_cube_map = false
                        },
                        Rhi::Texture::SamplerDesc{},
                        name
                    );
                };
                point_map = make_point_map(POINT_SHADOW_SIZE, "Point Shadow");
                point_fallback = make_point_map(4, "Point Shadow Fallback");
                system.GetFrameManager().GetSubmissionHelper().EnqueueTextureClear(*point_fallback, 1.0f);
                for (uint32_t i = 0; i < scene_descriptor_sets.size(); ++i) RefreshSets(i);
            }

            void RefreshSets(uint32_t frame) {
                for (uint32_t mask = 0; mask < 4; ++mask) {
                    auto &set = Sets(mask)[frame];
                    auto &directional = (mask & 1) && light_front_buffer.shadow_casting_light_count
                                            ? *shadow_maps[0]
                                            : *default_light_map;
                    auto &point = (mask & 2) && point_count ? *point_map : *point_fallback;
                    const auto offset = static_cast<size_t>(light_back_buffer->GetSliceOffset(frame));
                    const auto size = static_cast<size_t>(light_back_buffer->GetSliceSize());
                    const auto model_size = static_cast<size_t>(model_matrices_buffer->GetSize());
#if defined(ENGINE_RHI_BACKEND_VULKAN)
                    std::vector<Rhi::WriteDescriptorSet> writes(4);
                    for (auto &w : writes) w.set = set;
                    writes[0].binding = 0;
                    writes[0].type = Rhi::DescriptorType::UniformBuffer;
                    writes[0].buffer = light_back_buffer->GetBuffer();
                    writes[0].offset = offset;
                    writes[0].range = size;
                    writes[1].binding = 1;
                    writes[1].type = Rhi::DescriptorType::CombinedImageSampler;
                    writes[1].image_view = directional.GetImageView();
                    writes[2].binding = 3;
                    writes[2].type = Rhi::DescriptorType::StorageBuffer;
                    writes[2].buffer = model_matrices_buffer->GetBuffer();
                    writes[2].range = model_size;
                    writes[3].binding = 4;
                    writes[3].type = Rhi::DescriptorType::CombinedImageSampler;
                    writes[3].image_view = point.GetImageView();
                    device_context->UpdateDescriptorSets(writes);
#else
                    const Rhi::ResolvedBinding bindings[] = {
                        {.binding = 0,
                         .type = Rhi::DescriptorType::UniformBuffer,
                         .buffer = light_back_buffer->GetBufferRef(),
                         .offset = offset,
                         .range = size},
                        {.binding = 1,
                         .type = Rhi::DescriptorType::CombinedImageSampler,
                         .image_view = directional.GetViewRef({})},
                        {.binding = 3,
                         .type = Rhi::DescriptorType::StorageBuffer,
                         .buffer = model_matrices_buffer->GetBufferRef(),
                         .offset = 0,
                         .range = model_size},
                        {.binding = 4,
                         .type = Rhi::DescriptorType::CombinedImageSampler,
                         .image_view = point.GetViewRef({})}
                    };
                    set = device_context->GetDescriptorArena().Acquire(
                        scene_descriptor_set_layout, 0, false, false, bindings
                    );
#endif
                }
            }
        } scene{};

        struct Skybox {
            MaterialInstanceHandle skybox_material{};
        } skybox{};

        void Create(RenderSystem &system) {
            device_context = &system.GetDeviceContext();
            scene.Create(system);
        }
    };
    SceneDataManager::SceneDataManager(RenderSystem &system) noexcept :
        m_system(system), pimpl(std::make_unique<impl>()) {
    }

    SceneDataManager::~SceneDataManager() noexcept = default;

    void SceneDataManager::Create() {
        pimpl->Create(m_system);
    }

    void SceneDataManager::SetLightDirectional(uint32_t index, glm::vec3 direction, glm::vec3 intensity) noexcept {
        if (index >= MAX_SHADOW_CASTING_LIGHTS) {
            SDL_LogWarn(
                SDL_LOG_CATEGORY_RENDER,
                "Shadow casting light index %u is out of range (%u supported); the light is ignored.",
                index,
                MAX_SHADOW_CASTING_LIGHTS
            );
            return;
        }
        pimpl->scene.light_front_buffer.shadow_casting.light_source[index] = glm::vec4(direction, 0.0f);
        pimpl->scene.light_front_buffer.shadow_casting.light_color[index] = glm::vec4(intensity, 0.0f);
    }

    void SceneDataManager::SetLightDirectional(
        uint32_t index,
        glm::vec3 direction,
        glm::vec3 intensity,
        const glm::mat4 &camera_view,
        const glm::mat4 &camera_projection,
        float camera_near,
        float camera_far,
        float shadow_distance,
        uint32_t cascade_count
    ) noexcept {
        if (index >= MAX_SHADOW_CASTING_LIGHTS) {
            SDL_LogWarn(
                SDL_LOG_CATEGORY_RENDER,
                "Shadow casting light index %u is out of range (%u supported); the light is ignored.",
                index,
                MAX_SHADOW_CASTING_LIGHTS
            );
            return;
        }
        SetLightDirectional(index, direction, intensity);

        // Clamp the configuration before it reaches the fit, so that a
        // hand-edited or stale serialized value cannot produce degenerate cascades.
        const float distance = (std::isfinite(shadow_distance) && shadow_distance > MIN_SHADOW_DISTANCE)
                                   ? shadow_distance
                                   : MIN_SHADOW_DISTANCE;
        const uint32_t cascades = std::clamp(cascade_count, 1u, MAX_SHADOW_CASCADES);

        const ShadowCascadeFit fitted = FitShadowCascades(
            ShadowCascadeFitParams{
                .direction = direction,
                .camera_view = camera_view,
                .camera_projection = camera_projection,
                .camera_near = camera_near,
                .camera_far = camera_far,
                .shadow_distance = distance,
                .cascade_count = cascades,
            }
        );
        if (!fitted.valid) {
            // Degenerate direction or slice: keep the previous frame's cascades
            // rather than uploading matrices that could not be inverted.
            SDL_LogWarn(
                SDL_LOG_CATEGORY_RENDER,
                "Shadow cascade fit for light %u was rejected; the previous frame's cascades are kept.",
                index
            );
            return;
        }

        auto &light = pimpl->scene.light_front_buffer.shadow_casting;
        for (uint32_t cascade = 0; cascade < MAX_SHADOW_CASCADES; cascade++) {
            light.light_matrices[index * MAX_SHADOW_CASCADES + cascade] = fitted.matrices[cascade];
        }
        light.cascade_splits[index] = fitted.splits;
        light.light_cascade_count[index].count = fitted.count;
    }

    uint32_t SceneDataManager::GetLightCascadeCount(uint32_t index) const noexcept {
        if (index >= MAX_SHADOW_CASTING_LIGHTS) return 0;
        return pimpl->scene.light_front_buffer.shadow_casting.light_cascade_count[index].count;
    }

    glm::mat4 SceneDataManager::GetLightCascadeMatrix(uint32_t index, uint32_t cascade) const noexcept {
        if (index >= MAX_SHADOW_CASTING_LIGHTS || cascade >= MAX_SHADOW_CASCADES) return glm::mat4{1.0f};
        return pimpl->scene.light_front_buffer.shadow_casting.light_matrices[index * MAX_SHADOW_CASCADES + cascade];
    }

    void SceneDataManager::SetLightPoint(
        uint32_t index, glm::vec3 position, glm::vec3 intensity, float radius
    ) noexcept {
        if (index >= MAX_NON_SHADOW_CASTING_LIGHTS) return;
        pimpl->scene.additional[index] = {position, intensity, radius, true, true};
        PackAdditionalLights();
    }

    void SceneDataManager::SetLightCone(uint32_t, glm::vec3, glm::vec3, float, float) noexcept {
        assert(!"Unimplemented");
    }

    void SceneDataManager::SetLightDirectionalNonShadowCasting(
        uint32_t index, glm::vec3 direction, glm::vec3 intensity
    ) noexcept {
        if (index >= MAX_NON_SHADOW_CASTING_LIGHTS) return;
        pimpl->scene.additional[index] = {direction, intensity};
        PackAdditionalLights();
    }

    void SceneDataManager::SetLightPointNonShadowCasting(
        uint32_t index, glm::vec3 position, glm::vec3 intensity
    ) noexcept {
        if (index >= MAX_NON_SHADOW_CASTING_LIGHTS) return;
        pimpl->scene.additional[index] = {position, intensity, 10, true};
        PackAdditionalLights();
    }

    RenderTargetTexture &SceneDataManager::GetShadowMapTexture(uint32_t index) noexcept {
        assert(index < MAX_SHADOW_CASTING_LIGHTS && "Only budgeted shadow map slots have storage.");
        auto &shadow_map = pimpl->scene.shadow_maps[index];
        assert(shadow_map && "Shadow map storage is allocated when the manager is created.");
        return *shadow_map;
    }

    void SceneDataManager::SetLight(uint32_t index, std::shared_ptr<void> light) noexcept {
        if (index >= MAX_SHADOW_CASTING_LIGHTS) {
            SDL_LogWarn(
                SDL_LOG_CATEGORY_RENDER,
                "Shadow casting light index %u is out of range (%u supported); the binding is ignored.",
                index,
                MAX_SHADOW_CASTING_LIGHTS
            );
            return;
        }
        pimpl->scene.bound_light_components[index] = light;
    }

    void SceneDataManager::SetLightNonShadowCasting(uint32_t index, std::shared_ptr<void> light) noexcept {
        assert(index < MAX_NON_SHADOW_CASTING_LIGHTS);
        pimpl->scene.bound_light_components[MAX_SHADOW_CASTING_LIGHTS + index] = light;
    }

    void SceneDataManager::SetLightCount(uint32_t count) noexcept {
        if (count > MAX_SHADOW_CASTING_LIGHTS) {
            SDL_LogWarn(
                SDL_LOG_CATEGORY_RENDER,
                "%u shadow casting lights were reported, but only %u are supported; the extra ones are ignored.",
                count,
                MAX_SHADOW_CASTING_LIGHTS
            );
            count = MAX_SHADOW_CASTING_LIGHTS;
        }
        pimpl->scene.light_front_buffer.shadow_casting_light_count = count;
    }

    uint32_t SceneDataManager::GetNumShadowCastingLights() const noexcept {
        return pimpl->scene.light_front_buffer.shadow_casting_light_count;
    }

    void SceneDataManager::SetLightCountNonShadowCasting(uint32_t count) noexcept {
        // Exactly the maximum is valid: the last light still has a slot.
        assert(count <= MAX_NON_SHADOW_CASTING_LIGHTS);
        count = std::min(count, MAX_NON_SHADOW_CASTING_LIGHTS);
        auto &data = pimpl->scene;
        std::fill(data.additional.begin() + count, data.additional.end(), AdditionalLight{});
        data.light_front_buffer.non_shadow_casting_light_count = count;
        PackAdditionalLights();
    }

    void SceneDataManager::SetAdditionalLights(std::span<const AdditionalLight> lights) noexcept {
        auto count = std::min<size_t>(lights.size(), MAX_NON_SHADOW_CASTING_LIGHTS);
        std::copy_n(lights.begin(), count, pimpl->scene.additional.begin());
        SetLightCountNonShadowCasting(static_cast<uint32_t>(count));
    }

    std::span<const SceneDataManager::AdditionalLight> SceneDataManager::GetAdditionalLights() const noexcept {
        return {pimpl->scene.additional.data(), pimpl->scene.light_front_buffer.non_shadow_casting_light_count};
    }

    glm::vec4 SceneDataManager::GetPointParams(uint32_t i) const noexcept {
        return i < MAX_NON_SHADOW_CASTING_LIGHTS ? pimpl->scene.light_front_buffer.point_params[i] : glm::vec4{};
    }

    uint32_t SceneDataManager::GetPointShadowCount() const noexcept {
        return pimpl->scene.point_count;
    }

    glm::mat4 SceneDataManager::GetPointVP(uint32_t i) const noexcept {
        return i < POINT_LAYERS ? pimpl->scene.light_front_buffer.point_vp[i] : glm::mat4{1};
    }

    void SceneDataManager::PackAdditionalLights() noexcept {
        auto &data = pimpl->scene;
        auto &ubo = data.light_front_buffer;
        data.point_count = 0;
        ubo.non_shadow_casting = {};
        std::fill_n(ubo.point_params, MAX_NON_SHADOW_CASTING_LIGHTS, glm::vec4{});
        for (uint32_t i = 0; i < ubo.non_shadow_casting_light_count; ++i) {
            const auto &light = data.additional[i];
            if (light.point) {
                const auto p = light.source;
                if (!(light.range > 0) || !std::isfinite(light.range) || !std::isfinite(p.x) || !std::isfinite(p.y)
                    || !std::isfinite(p.z))
                    continue;
                float r = std::clamp(light.range, 0.01f, 10000.0f);
                auto &params = ubo.point_params[i];
                params = {r, 1.0f / (r * r), std::min(0.05f, 0.005f * r), 0};
                if (light.request_shadow && data.point_count < MAX_POINT_SHADOW_LIGHTS) {
                    auto views = BuildPointShadowViews(p, params.z, r);
                    if (views) {
                        std::copy(views->begin(), views->end(), ubo.point_vp + data.point_count * POINT_SHADOW_FACES);
                        params.w = static_cast<float>(++data.point_count);
                    }
                }
            }
            ubo.non_shadow_casting.light_source[i] = glm::vec4(light.source, light.point ? 1.0f : 0.0f);
            ubo.non_shadow_casting.light_color[i] = glm::vec4(light.intensity, 0);
        }
    }

    void SceneDataManager::SetSkyboxMaterial(MaterialInstanceHandle material) noexcept {
        auto *material_manager = m_system.GetRenderResourceManager<MaterialInstanceManager>();
        if (pimpl->skybox.skybox_material.IsValid()) {
            material_manager->Release(pimpl->skybox.skybox_material);
        }
        pimpl->skybox.skybox_material = material;
    }

    void SceneDataManager::UploadSceneData(uint32_t frame_in_flight) const noexcept {
        // TODO: use some dirty bit check to avoid memory write.
        std::memcpy(
            pimpl->scene.light_back_buffer->GetSlicePtr(frame_in_flight),
            &pimpl->scene.light_front_buffer,
            sizeof(pimpl->scene.light_front_buffer)
        );
        pimpl->scene.light_back_buffer->FlushSlice(frame_in_flight);

        pimpl->scene.RefreshSets(frame_in_flight);
    }

    RenderTargetTexture &SceneDataManager::GetPointShadowMapTexture() noexcept {
        return *pimpl->scene.point_map;
    }

    void SceneDataManager::FetchLightData() noexcept {
        for (auto p : pimpl->scene.bound_light_components) {
            // ...
        }
    }

    void SceneDataManager::DrawSkybox(
        CommandBuffer &cb, uint32_t frame_in_flight, glm::mat4 pv_mat, Rhi::Extent2D extent
    ) const {
        if (!pimpl->skybox.skybox_material.IsValid()) return;

        auto *material =
            m_system.GetRenderResourceManager<MaterialInstanceManager>()->Resolve(pimpl->skybox.skybox_material);
        if (!material) return;

        const Rhi::Rect2D scissor{{0, 0}, {extent.width, extent.height}};
        cb.SetupViewport(static_cast<float>(extent.width), static_cast<float>(extent.height), scissor);

        auto tpl = material->GetLibrary().FindMaterialTemplate("SKYBOX", {{0}, cb.GetRenderingInfo()});
        if (!tpl) return;
        auto material_binding = material->UpdateGPUInfo(*tpl, frame_in_flight);

        auto &encoder = cb.GetEncoder();
        encoder.BindGraphicsPipeline(tpl->GetPipeline(), tpl->GetPipelineLayout(), tpl->GetDepthStencilState());
        // Every group the pipeline layout declares is bound, including the ones this draw does
        // not read: a backend whose bind groups are all part of the pipeline's interface
        // rejects a draw with a group left unset, while Vulkan reads only the groups the shader
        // uses. Binding them costs two calls and makes the same scene draw on both.
        encoder.BindGraphicsDescriptorSet(0, GetLightDescriptorSet(frame_in_flight), tpl->GetPipelineLayout());
        encoder.BindGraphicsDescriptorSet(
            1, m_system.GetCameraManager().GetDescriptorSet(frame_in_flight), tpl->GetPipelineLayout()
        );
        encoder.BindGraphicsDescriptorSet(
            2, material_binding.set, tpl->GetPipelineLayout(), material_binding.dynamic_offsets
        );
        // camera PV matrix is pushed directly.
        encoder.PushConstants(std::as_bytes(std::span{&pv_mat, 1}));
        // Vertex info is embedded in the skybox.vert shader.
        encoder.Draw(36, 1, 0, 0);
    }

    void SceneDataManager::SetShadowPassActive(bool active) noexcept {
        pimpl->scene.shadow_pass_active = active;
    }

    Rhi::DescriptorSetHandle SceneDataManager::GetLightDescriptorSet(
        uint32_t frame_in_flight, uint32_t shadow_mask
    ) const noexcept {
        return pimpl->scene.Sets(pimpl->scene.shadow_pass_active ? 0 : (shadow_mask & 3))[frame_in_flight];
    }

    Rhi::DescriptorSetLayoutHandle SceneDataManager::GetLightDescriptorSetLayout() const noexcept {
        return pimpl->scene.scene_descriptor_set_layout.handle;
    }
    Rhi::PipelineLayoutHandle SceneDataManager::GetCommonPipelineLayout() const noexcept {
        return pimpl->scene.scene_common_pipeline_layout;
    }

    void SceneDataManager::EnsureModelMatricesCapacity(uint32_t element_count) {
        const size_t required = static_cast<size_t>(std::max(1u, element_count)) * sizeof(glm::mat4);
        pimpl->scene.model_matrices_buffer->EnsureCapacity(m_system.GetAllocatorState(), required);
    }

    Rhi::ComputeBuffer &SceneDataManager::GetModelMatricesBuffer() noexcept {
        return *pimpl->scene.model_matrices_buffer;
    }
} // namespace Engine::RenderSystemState
