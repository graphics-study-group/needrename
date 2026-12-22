#ifndef FRAMEWORK_WORLD_WORLDSYSTEM_INCLUDED
#define FRAMEWORK_WORLD_WORLDSYSTEM_INCLUDED

#include "Framework/framework_export.h"
#include "Handle.h"
#include <Asset/AssetRef.h>
#include <memory>
#include <random>
#include <unordered_map>
#include <unordered_set>

namespace Engine {
    class SystemManager;
    class Camera;
    class Scene;
    class LevelAsset;
    class LightComponent;
    class RenderSystem;
    namespace RenderSystemState {
        class CameraManager;
        class SceneDataManager;
    } // namespace RenderSystemState

    /** @brief Manages scenes and supplies the renderer with data from the main scene. */
    class FRAMEWORK_API WorldSystem {
    public:
        /**
         * @brief Create a world whose scenes share the supplied manager.
         *
         * @param systems Manager that must outlive the world.
         */
        explicit WorldSystem(SystemManager &systems);

        WorldSystem(const WorldSystem &) = delete;
        WorldSystem &operator=(const WorldSystem &) = delete;

        /** @brief Release the scenes and skybox while their dependencies are available. */
        void Shutdown() noexcept;
        ~WorldSystem();

        /**
         * @brief Publish scene data for the frame.
         *
         * @param render_system Renderer receiving scene updates.
         */
        void UpdateRendererData(RenderSystem &render_system);

        /** @brief Get the active camera, or nullptr if absent. */
        std::shared_ptr<Camera> GetActiveCamera() const noexcept;

        /**
         * @brief Find the main scene shadow caster.
         *
         * @return The first eligible directional light in component order, or nullptr.
         */
        LightComponent *GetShadowCastingLight() const noexcept;

        /**
         * @brief Select a camera for the main scene.
         *
         * @param camera_comp Camera component handle.
         * @param registrar Optional manager to register the camera with.
         */
        void SetActiveCamera(
            ComponentHandle camera_comp, RenderSystemState::CameraManager *registrar = nullptr
        ) noexcept;

        /** @brief Access the active runtime scene. */
        Scene &GetMainSceneRef();

        /**
         * @brief Look up a required scene.
         *
         * @param sceneID World-assigned identifier.
         * @return The scene. An unknown ID raises std::runtime_error.
         */
        Scene &GetSceneRef(uint32_t sceneID);

        /**
         * @brief Look up an optional scene.
         *
         * @param sceneID World-assigned identifier.
         * @return The scene or nullptr.
         */
        Scene *GetScenePtr(uint32_t sceneID);

        /** @brief Create an auxiliary scene with rendering and physics disabled. */
        Scene &CreateScene();

        /** @brief Release scenes held only by the world registry. */
        void ClearUnusedScenes();

        /**
         * @brief Save the main scene, active camera and skybox.
         *
         * @param level_asset Destination level.
         */
        void SaveLevelToAsset(LevelAsset &level_asset);

    protected:
        SystemManager &m_systems;
        ComponentHandle m_active_camera{};
        std::shared_ptr<Scene> m_main_scene{};

        std::unordered_map<uint32_t, std::shared_ptr<Scene>> m_scene_map{};
        uint32_t m_scene_id_gen{1};

    public:
        AssetRef m_skybox_material{};

    private:
        /**
         * @brief Publish scene lights.
         *
         * @param scene_data_manager Renderer scene data.
         */
        void UpdateLightData(RenderSystemState::SceneDataManager &scene_data_manager);

        /** @brief Lights with an active shadow-caster conflict warning. */
        std::unordered_set<uint32_t> m_demoted_shadow_lights{};
    };
} // namespace Engine
#endif // FRAMEWORK_WORLD_WORLDSYSTEM_INCLUDED
