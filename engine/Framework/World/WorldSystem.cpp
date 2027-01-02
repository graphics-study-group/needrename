#include "WorldSystem.h"
#include "EventQueue.h"
#include <AnnoRefl/Type.h>
#include <Core/Delegate/Delegate.h>
#include <Framework/Component/RenderComponent/CameraComponent.h>
#include <Framework/Component/RenderComponent/LightComponent.h>
#include <Framework/Component/RenderComponent/RendererComponent.h>
#include <Framework/Component/TransformComponent/TransformComponent.h>
#include <Framework/MainClass.h>
#include <Framework/Object/GameObject.h>
#include <Render/Pipeline/Renderer/Camera.h>
#include <Render/RenderSystem.h>
#include <Render/RenderSystem/CameraManager.h>
#include <Render/RenderSystem/RendererManager.h>
#include <Render/RenderSystem/SceneDataManager.h>

#include <AnnoRefl/serialization.h>
#include <Asset/AssetRef.h>
#include <Framework/Scene/LevelAsset.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace Engine {
    WorldSystem::WorldSystem(SystemManager &systems) : m_systems(systems) {
        uint32_t sceneID = m_scene_id_gen++;
        m_scene_map[sceneID] = std::shared_ptr<Scene>(new Scene(m_systems, sceneID, true, true));
        m_main_scene = m_scene_map[sceneID];
    }

    WorldSystem::~WorldSystem() = default;
    void WorldSystem::Shutdown() noexcept {
        for (auto &[id, scene] : m_scene_map) scene->Clear();
        m_main_scene.reset();
        m_scene_map.clear();
        m_skybox_material.Release();
    }

    LightComponent *WorldSystem::GetShadowCastingLight() const noexcept {
        // The first flagged directional light in the scene's component order holds
        // the role. Components are appended when the command queue is flushed and
        // removal keeps the remaining order, so the list is creation order: this
        // is the earliest created light without inspecting handles or any light
        // parameter. `UpdateLightData` applies the same rule during its own scan.
        for (auto &comp : m_main_scene->GetComponents()) {
            auto *light = dynamic_cast<LightComponent *>(comp.get());
            if (light != nullptr && light->m_cast_shadow && light->m_type == LightType::Directional) {
                return light;
            }
        }
        return nullptr;
    }

    namespace {
        uint64_t LightKey(ComponentHandle handle) noexcept {
            return (uint64_t{handle.GetSceneID()} << 32) | handle.GetID();
        }
    } // namespace

    WorldSystem::LightState WorldSystem::GetLightState(ComponentHandle handle) const noexcept {
        auto it = m_light_states.find(LightKey(handle));
        return it == m_light_states.end() ? LightState{} : it->second;
    }

    void WorldSystem::UpdateLightData(RenderSystemState::SceneDataManager &scene_data_manager) {
        auto *holder = GetShadowCastingLight();
        std::vector<LightComponent *> additional;
        decltype(m_light_states) states;
        for (auto &component : m_main_scene->GetComponents()) {
            auto *light = dynamic_cast<LightComponent *>(component.get());
            if (!light || light == holder) continue;
            auto previous = GetLightState(light->GetHandle());
            auto &state = states[LightKey(light->GetHandle())];
            auto *owner = light->GetParentGameObject();
            const char *name = owner->m_name.c_str();
            if (light->m_type == LightType::Spot) {
                if (previous.admission != LightAdmission::Invalid)
                    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Unsupported spot light '%s'.", name);
                state.admission = LightAdmission::Invalid;
                continue;
            }
            if (light->m_type == LightType::Point) {
                const auto p = owner->GetWorldTransform().GetPosition();
                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || !std::isfinite(light->m_range)
                    || light->m_range <= 0.0f) {
                    state.admission = LightAdmission::Invalid;
                    if (previous.admission != state.admission)
                        SDL_LogWarn(
                            SDL_LOG_CATEGORY_APPLICATION, "Invalid point light position or range for '%s'.", name
                        );
                    continue;
                }
                state.range = std::clamp(light->m_range, 0.01f, 10000.0f);
                state.clamped = state.range != light->m_range;
                if (state.clamped && !previous.clamped)
                    SDL_LogWarn(
                        SDL_LOG_CATEGORY_APPLICATION, "Point light '%s' range clamped to %g.", name, state.range
                    );
            } else if (light->m_cast_shadow) {
                state.demoted = true;
                if (!previous.demoted)
                    SDL_LogWarn(
                        SDL_LOG_CATEGORY_APPLICATION,
                        "Directional light '%s' lost shadow role to '%s'.",
                        name,
                        holder->GetParentGameObject()->m_name.c_str()
                    );
            }
            if (additional.size() >= RenderSystemState::SceneDataManager::MAX_NON_SHADOW_CASTING_LIGHTS) {
                state.admission = LightAdmission::Overflow;
                if (previous.admission != state.admission)
                    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Additional light limit exceeded for '%s'.", name);
                continue;
            }
            state.admission = LightAdmission::Admitted;
            state.index = static_cast<int>(additional.size());
            additional.push_back(light);
        }

        // The cascades follow the active camera; without one the lights keep
        // their previous fit, so no invalid shadow sampling can occur.
        const auto active_camera = GetActiveCamera();

        const uint32_t casting_count = holder ? 1u : 0u;
        scene_data_manager.SetLightCount(casting_count);
        for (uint32_t i = 0; i < casting_count; ++i) {
            auto transform = holder->GetParentGameObject()->GetWorldTransform();
            const glm::vec3 direction = glm::normalize(transform.GetRotation() * glm::vec3(0.0f, 1.0f, 0.0f));
            const glm::vec3 radiance = holder->m_color * holder->m_intensity;
            if (active_camera) {
                // The shadow distance and the cascade count are clamped inside
                // the scene data manager, next to the fit that consumes them.
                scene_data_manager.SetLightDirectional(
                    i,
                    direction,
                    radiance,
                    active_camera->GetViewMatrix(),
                    active_camera->GetProjectionMatrix(),
                    active_camera->m_clipping_near,
                    active_camera->m_clipping_far,
                    holder->m_shadow_distance,
                    holder->m_cascade_count
                );
            } else {
                scene_data_manager.SetLightDirectional(i, direction, radiance);
            }
        }
        std::vector<RenderSystemState::SceneDataManager::AdditionalLight> inputs;
        for (auto *light : additional) {
            auto transform = light->GetParentGameObject()->GetWorldTransform();
            const bool point = light->m_type == LightType::Point;
            const auto source =
                point ? transform.GetPosition() : glm::normalize(transform.GetRotation() * glm::vec3(0, 1, 0));
            inputs.push_back(
                {source,
                 light->m_color * light->m_intensity,
                 states.at(LightKey(light->GetHandle())).range,
                 point,
                 point && light->m_cast_shadow}
            );
        }
        scene_data_manager.SetAdditionalLights(inputs);
        uint32_t assigned = 0;
        for (auto *light : additional) {
            auto &state = states.at(LightKey(light->GetHandle()));
            if (!inputs[state.index].request_shadow) continue;
            state.shadow_slot = static_cast<int>(scene_data_manager.GetPointParams(state.index).w) - 1;
            if (state.shadow_slot >= 0) {
                ++assigned;
            } else {
                state.projection_failed = assigned < RenderSystemState::SceneDataManager::MAX_POINT_SHADOW_LIGHTS;
                state.shadow_overflow = !state.projection_failed;
                const auto previous = GetLightState(light->GetHandle());
                if (previous.shadow_overflow != state.shadow_overflow
                    || previous.projection_failed != state.projection_failed)
                    SDL_LogWarn(
                        SDL_LOG_CATEGORY_APPLICATION,
                        "Point light '%s' (%u) remains unshadowed. %s",
                        light->GetParentGameObject()->m_name.c_str(),
                        light->GetHandle().GetID(),
                        state.shadow_overflow ? "Point shadow limit reached." : "Invalid point shadow projection."
                    );
            }
        }
        m_light_states = std::move(states);
    }

    void WorldSystem::UpdateRendererData(RenderSystem &render_system) {
        auto &scene = GetMainSceneRef();

        // Camera matrices are frame data: the view matrix is derived from the
        // parent's world transform, and `CameraComponent::Tick` only runs while the
        // scene is stepped. A host that renders without stepping it (the editor
        // before the game is started) still needs the current pose, both for the
        // view it draws and for the shadow cascades fitted to it below.
        if (auto *camera_component = scene.GetComponent<CameraComponent>(m_active_camera)) {
            camera_component->UpdateViewMatrix();
        }

        for (auto &comp : scene.GetComponents()) {
            if (auto *renderer_comp = dynamic_cast<RendererComponent *>(comp.get())) {
                renderer_comp->PreRenderUpdate();
            }
        }

        UpdateLightData(render_system.GetSceneDataManager());
    }

    std::shared_ptr<Camera> WorldSystem::GetActiveCamera() const noexcept {
        auto camera_comp = m_main_scene->GetComponent<CameraComponent>(m_active_camera);
        if (camera_comp) return camera_comp->m_camera;
        return nullptr;
    }

    void WorldSystem::SetActiveCamera(
        ComponentHandle camera_comp, RenderSystemState::CameraManager *registrar
    ) noexcept {
        m_active_camera = camera_comp;
        if (registrar) {
            registrar->RegisterCamera(GetActiveCamera());
        }
    }

    Scene &WorldSystem::GetMainSceneRef() {
        return *m_main_scene;
    }
    Scene &WorldSystem::GetSceneRef(uint32_t sceneID) {
        if (m_scene_map.find(sceneID) == m_scene_map.end()) throw std::runtime_error("Scene not found.");
        return *m_scene_map[sceneID];
    }
    Scene *WorldSystem::GetScenePtr(uint32_t sceneID) {
        if (m_scene_map.find(sceneID) == m_scene_map.end()) return nullptr;
        return m_scene_map[sceneID].get();
    }
    Scene &WorldSystem::CreateScene() {
        uint32_t sceneID = m_scene_id_gen++;
        m_scene_map[sceneID] = std::shared_ptr<Scene>(new Scene(m_systems, sceneID, false, false));
        return *m_scene_map[sceneID];
    }
    void WorldSystem::ClearUnusedScenes() {
        for (auto it = m_scene_map.begin(); it != m_scene_map.end();) {
            if (it->second.use_count() == 1) {
                // OnDestroy can resolve its owner only while the scene is still registered.
                it->second->Clear();
                it = m_scene_map.erase(it);
            } else {
                ++it;
            }
        }
    }

    void WorldSystem::SaveLevelToAsset(LevelAsset &level_asset) {
        level_asset.m_default_camera = m_active_camera;
        level_asset.m_skybox_material = m_skybox_material;
        level_asset.SaveFromScene(*m_main_scene);
    }
} // namespace Engine
