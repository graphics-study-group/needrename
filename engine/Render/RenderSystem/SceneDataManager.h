#ifndef RENDERSYSTEM_SCENEDATAMANAGER
#define RENDERSYSTEM_SCENEDATAMANAGER

#include "Render/Resource/RenderResourceHandle.h"
#include "Render/render_export.h"
#include "Rhi/RhiTypes.h"

#include <glm.hpp>
#include <memory>
#include <span>

namespace vk {
    class DescriptorSet;
    class DescriptorSetLayout;
    class PipelineLayout;
    struct Extent2D;
} // namespace vk

namespace Engine {
    namespace Rhi {
        class ComputeBuffer;
    }
    class RenderSystem;
    class CommandBuffer;
    class RenderTargetTexture;

    namespace RenderSystemState {
        /**
         * @brief Aggregated manager for scene data, such as lights and skybox.
         */
        class RENDER_API SceneDataManager {
        public:
            /**
             * @brief Number of shadow-casting light slots.
             *
             * One directional light casts shadows at any time, so this is both
             * the number of shadow map array textures the manager allocates and
             * the number of shadow map slots the shader can sample. A scene that
             * flags several directional lights keeps the earliest created one.
             *
             * `builtin_assets/shaders/include/engine/interface.glsl` should
             * be modified accordingly if this constant is changed.
             */
            static constexpr uint32_t MAX_SHADOW_CASTING_LIGHTS = 1;

            /**
             * @brief Maximal cascades stored for one shadow-casting light.
             *
             * Affects the uniform buffer size, the array layer count of every
             * shadow map and the shader's cascade selection.
             *
             * `builtin_assets/shaders/include/engine/interface.glsl` should
             * be modified accordingly if this constant is changed.
             */
            static constexpr uint32_t MAX_SHADOW_CASCADES = 4;

            /**
             * @brief Edge length in texels of one cascade's shadow map.
             *
             * The cascade fit snaps its orthographic extents to this texel
             * grid, and the manager allocates every shadow map layer at this
             * resolution.
             *
             * `builtin_assets/shaders/include/engine/shadow.glsl` should be
             * modified accordingly if this constant is changed; the shadow
             * sampling converts its PCF radius and normal offset from texels with
             * it, so a mismatch only softens shadows instead of failing.
             */
            static constexpr uint32_t SHADOWMAP_SIZE = 2048;

            /**
             * @brief Scale and bias from light space clip coordinates to shadow map UVs.
             *
             * The y scale is the backend's framebuffer convention: a texture's v axis and a
             * framebuffer's rows both run downwards, but Vulkan's clip space points y down
             * while the standard WebGPU's points y up. The shadow shader samples with this
             * transform, so the row it reads is the row the shadow pass rasterised the point
             * into.
             *
             * The value travels to the shader in the scene uniform block; the shader does not
             * duplicate the convention.
             */
            static glm::vec4 ShadowUvScaleBias() noexcept {
#if defined(ENGINE_RHI_BACKEND_VULKAN)
                return glm::vec4{0.5f, 0.5f, 0.5f, 0.5f};
#else
                return glm::vec4{0.5f, -0.5f, 0.5f, 0.5f};
#endif
            }

            /**
             * @brief Maximum additional lights, including shadowed points.
             *
             * Affects uniform buffer size.
             *
             * `builtin_assets/shaders/include/engine/interface.glsl` should
             * be modified accordingly if this constant is changed.
             */
            static constexpr uint32_t MAX_NON_SHADOW_CASTING_LIGHTS = 16;
            static constexpr uint32_t MAX_POINT_SHADOW_LIGHTS = 4;
            static constexpr uint32_t POINT_SHADOW_FACES = 6;
            static constexpr uint32_t POINT_SHADOW_SIZE = 512;
            static constexpr uint32_t POINT_SHADOW_BORDER = 2;
            static constexpr uint32_t POINT_LAYERS = MAX_POINT_SHADOW_LIGHTS * POINT_SHADOW_FACES;
            /// A point stores a position. A directional stores its incident direction.
            struct AdditionalLight {
                glm::vec3 source{}, intensity{};
                float range{10};
                bool point{}, request_shadow{};
            };
            void SetAdditionalLights(std::span<const AdditionalLight>) noexcept;
            std::span<const AdditionalLight> GetAdditionalLights() const noexcept;
            /// Range, inverse squared range, near plane and one-based shadow slot (zero when unassigned).
            glm::vec4 GetPointParams(uint32_t index) const noexcept;
            uint32_t GetPointShadowCount() const noexcept;
            glm::mat4 GetPointVP(uint32_t layer) const noexcept;

        private:
            void PackAdditionalLights() noexcept;

        public:
            /**
             * @brief Initial reservation of model matrices stored in the scene buffer.
             *
             * This determines the size of the model matrix storage buffer at
             * set 0 binding 3 when the manager is created. It is an initial
             * reservation rather than a cap: the buffer grows in place on
             * demand through `EnsureModelMatricesCapacity`, and should be large
             * enough that the early frames do not reallocate repeatedly.
             */
            static constexpr uint32_t MAX_MODEL_MATRICES = 128;

        private:
            RenderSystem &m_system;
            struct impl;
            std::unique_ptr<impl> pimpl;

        public:
            SceneDataManager(RenderSystem &system) noexcept;
            ~SceneDataManager() noexcept;

            /**
             * @brief Create the manager by allocating uniform buffers,
             * descriptor set layouts, pipeline layouts and the fixed shadow map
             * storage.
             */
            void Create();

            /**
             * @brief Set the shadow-casting light tracked by the index to be a
             * directional light, keeping its previously fitted shadow cascades.
             *
             * Use this when no camera data is available for the frame; the
             * light keeps lighting the scene through its last cascade fit.
             *
             * @param index     Slot of the shadow-casting light.
             * @param direction Unit vector the light travels along, pointing from the light towards the scene.
             * @param intensity Linear RGB colour multiplied by the light's strength.
             */
            void SetLightDirectional(uint32_t index, glm::vec3 direction, glm::vec3 intensity) noexcept;

            /**
             * @brief Set a shadow-casting directional light and refit its shadow cascades.
             *
             * The cascades are fitted to slices of the given camera frustum, so
             * the light's own world position takes no part in the fit: the
             * shadow coverage follows the camera. Each cascade gets a tight
             * orthographic frustum around its slice, its near plane is pushed
             * towards the light by the cascade box's width, and the lateral
             * extents are grown and snapped to whole shadow texels.
             *
             * `shadow_distance` and `cascade_count` are clamped to their
             * supported ranges, and a fit that cannot produce finite matrices
             * leaves the light's previous cascades untouched.
             *
             * @param index             Slot of the shadow-casting light.
             * @param direction         Unit vector the light travels along, pointing from the light towards the scene.
             * @param intensity         Linear RGB colour multiplied by the light's strength.
             * @param camera_view       View matrix of the camera the shadows are fitted to.
             * @param camera_projection Projection matrix of that camera.
             * @param camera_near       Near clipping distance of that camera.
             * @param camera_far        Far clipping distance of that camera.
             * @param shadow_distance   Distance from the camera that shadows reach, in world units.
             * @param cascade_count     Number of cascades to fit (clamped to 1..MAX_SHADOW_CASCADES).
             */
            void SetLightDirectional(
                uint32_t index,
                glm::vec3 direction,
                glm::vec3 intensity,
                const glm::mat4 &camera_view,
                const glm::mat4 &camera_projection,
                float camera_near,
                float camera_far,
                float shadow_distance,
                uint32_t cascade_count
            ) noexcept;

            /**
             * @brief Get the number of cascades a shadow-casting light currently has fitted.
             *
             * @param index Slot of the shadow-casting light.
             * @return The cascade count, or 0 when the light has no fitted cascades yet.
             */
            uint32_t GetLightCascadeCount(uint32_t index) const noexcept;

            /**
             * @brief Get the projection * view matrix of one cascade of a shadow-casting light.
             *
             * This is the matrix the shadow map of that cascade was rendered with,
             * i.e. what the shader reads back as `light_vp_matrix[index * MAX_SHADOW_CASCADES + cascade]`.
             *
             * @param index   Slot of the shadow-casting light.
             * @param cascade Cascade of that light.
             * @return The cascade's matrix, or the identity when the slot is unused.
             */
            glm::mat4 GetLightCascadeMatrix(uint32_t index, uint32_t cascade) const noexcept;

            /// @brief Request shadows at an additional light index.
            void SetLightPoint(uint32_t index, glm::vec3 position, glm::vec3 intensity, float radius) noexcept;

            /// @todo unimplemented
            void SetLightCone(
                uint32_t index, glm::vec3 direction, glm::vec3 intensity, float inner_angle, float outer_angle
            ) noexcept;

            /**
             * @brief Set the none shadow-casting light tracked by the index to be a directional light.
             */
            void SetLightDirectionalNonShadowCasting(uint32_t index, glm::vec3 direction, glm::vec3 intensity) noexcept;

            /**
             * @brief Set the none shadow-casting light tracked by the index to be a point light.
             */
            void SetLightPointNonShadowCasting(uint32_t index, glm::vec3 position, glm::vec3 intensity) noexcept;

            /**
             * @brief Get the shadow map storage of a shadow-casting light slot.
             *
             * The manager allocates one D32SFLOAT array texture for every slot
             * the budget allows when it is created, and keeps it for its own
             * lifetime; there is no setter. A render graph borrows the storage
             * through `RenderGraphBuilder::ImportExternalResource`, so building
             * or rebuilding a graph never allocates, invalidates or
             * re-registers a shadow map.
             *
             * The texture holds one array layer per cascade and is sampled as a
             * 2D array shadow sampler, so its layer count matches
             * `MAX_SHADOW_CASCADES` to agree with the fallback map.
             *
             * @param index Slot of the shadow-casting light.
             * @return The slot's shadow map, writable so that a render graph can
             *         import it.
             */
            RenderTargetTexture &GetShadowMapTexture(uint32_t index) noexcept;

            /// @brief Borrow the six depth layers per point shadow slot.
            RenderTargetTexture &GetPointShadowMapTexture() noexcept;

            /**
             * @brief Set a shadow-casting light to be bound to a light component.
             *
             * Data are fetched from the component at the beginning of drawing process.
             * So if you want to set up light source manually via `SetLightX`
             * methods, you should set the light bound to that index to nullptr.
             */
            void SetLight(uint32_t index, std::shared_ptr<void> light) noexcept;

            /**
             * @brief Set a non shadow-casting light to be bound to a light component.
             *
             * Data are fetched from the component at the beginning of drawing process.
             * So if you want to set up light source manually via `SetLightX`
             * methods, you should set the light bound to that index to nullptr.
             */
            void SetLightNonShadowCasting(uint32_t index, std::shared_ptr<void> light) noexcept;

            /**
             * @brief Set how many shadow-casting  lights are there in the scene.
             *
             * This only affects the drawing process (i.e. how many lights are processed
             * by the shaders), and will not affect any data on the host side.
             *
             * A count above `MAX_SHADOW_CASTING_LIGHTS` is clamped to the
             * maximum instead of being rejected.
             */
            void SetLightCount(uint32_t count) noexcept;

            /**
             * @brief Get the number of shadow-casting lights in the scene.
             */
            uint32_t GetNumShadowCastingLights() const noexcept;

            /**
             * @brief Set how many none shadow-casting lights are there in the scene.
             *
             * This only affects the drawing process (i.e. how many lights are processed
             * by the shaders), and will not affect any data on the host side.
             */
            void SetLightCountNonShadowCasting(uint32_t count) noexcept;

            /**
             * @brief Set the current skybox material.
             *
             * The manager assumes that the material instance contains a MaterialLibrary which set a MaterialTemplate
             * with tag `SKYBOX`. The shader should not use any scene descriptor set.
             */
            void SetSkyboxMaterial(MaterialInstanceHandle material) noexcept;

            /**
             * @brief Upload the current scene data to GPU.
             *
             * Should be called only once before any draw calls.
             */
            void UploadSceneData(uint32_t frame_in_flight) const noexcept;

            /**
             * @brief Inform the manager to fetch all light data from registered
             * components.
             *
             * @todo Unimplemented.
             */
            void FetchLightData() noexcept;

            /**
             * @brief Record commands for drawing a skybox.
             *
             * This method should be called with in a render pass. You can use
             * `GraphicsCommandBuffer::BeginRendering()` or render graph to do
             * this.
             *
             * @param cb The command buffer to record commands into.
             * @param frame_in_flight The current frame in flight index.
             * @param pv_mat The projection-view matrix for skybox rendering.
             * @param extent The extent of the viewport.
             *
             * @todo It should be relocated and integrated with GraphicsCommandBuffer.
             */
            void DrawSkybox(CommandBuffer &cb, uint32_t frame_in_flight, glm::mat4 pv_mat, Rhi::Extent2D extent) const;

            /**
             * @brief Get the descriptor set pointing to the resources
             * of the current frame-in-flight.
             */
            Rhi::DescriptorSetHandle GetLightDescriptorSet(
                uint32_t frame_in_flight, uint32_t shadow_mask = 1
            ) const noexcept;

            /**
             * @brief Say whether the frame is recording a pass that writes a shadow map.
             *
             * A pass that draws into a shadow map also binds the scene set, and that set names
             * the shadow maps as sampled textures. Vulkan reads only what a shader uses; the
             * standard WebGPU interface refuses a pass whose attachment is also bound as a
             * resource, whether or not the shader reads it. While this is set, the scene set
             * names the fallback map instead, so the pass and its attachment do not overlap.
             *
             * @param active Whether a shadow map is currently an attachment.
             */
            void SetShadowPassActive(bool active) noexcept;

            /**
             * @brief Keep the shadow-pass flag set for as long as this object lives.
             *
             * A pass that throws or returns early still has to put the flag back, and a scope
             * object is what says that without repeating the call on every path.
             */
            class ShadowPassScope {
                const SceneDataManager *m_manager{nullptr};

            public:
                explicit ShadowPassScope(const SceneDataManager &manager) : m_manager(&manager) {
                    const_cast<SceneDataManager &>(manager).SetShadowPassActive(true);
                }
                ~ShadowPassScope() {
                    if (m_manager != nullptr) {
                        const_cast<SceneDataManager *>(m_manager)->SetShadowPassActive(false);
                    }
                }
                ShadowPassScope(const ShadowPassScope &) = delete;
                ShadowPassScope &operator=(const ShadowPassScope &) = delete;
            };

            /**
             * @brief Get the descriptor set layout containing lighting
             * information.
             */
            Rhi::DescriptorSetLayoutHandle GetLightDescriptorSetLayout() const noexcept;

            /**
             * @brief Acquire a pipeline layout that has descriptor set 0
             * correctly set up according to scene data.
             *
             * All graphics pipelines should therefore be compatible to
             * this common pipeline layout.
             */
            Rhi::PipelineLayoutHandle GetCommonPipelineLayout() const noexcept;

            /**
             * @brief Grow the model matrices buffer to hold at least a number of matrices.
             *
             * The buffer is sized in element (matrix) units and only ever
             * grows: a request at or below the current capacity leaves the
             * storage, its contents and its handle untouched. A request above
             * it replaces the storage in place, so the buffer object — and any
             * reference to it, such as a render graph's imported resource —
             * stays valid; only its handle and contents change.
             *
             * Call this before the frame's descriptor set is written, so that
             * the handle bound for the frame is final.
             *
             * @param element_count Minimum number of `glm::mat4` entries.
             */
            void EnsureModelMatricesCapacity(uint32_t element_count);

            /**
             * @brief Get the model matrices buffer owned by this manager.
             *
             * This is the only model matrices storage in the engine. Physics
             * does not hold a reference to it between calls: the frame's
             * producer is handed it for the duration of the call. The buffer
             * object is created once and never replaced, so a reference or
             * pointer taken here stays valid for the manager's lifetime.
             *
             * @return The buffer, writable so that a producer can fill it.
             */
            Rhi::ComputeBuffer &GetModelMatricesBuffer() noexcept;
        };
    } // namespace RenderSystemState
} // namespace Engine

#endif // RENDERSYSTEM_SCENEDATAMANAGER
