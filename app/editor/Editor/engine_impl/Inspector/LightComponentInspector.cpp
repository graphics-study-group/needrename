#include "LightComponentInspector.h"

#include <Framework/Component/RenderComponent/LightComponent.h>
#include <Framework/MainClass.h>
#include <Framework/Object/GameObject.h>
#include <Framework/World/WorldSystem.h>
#include <Render/RenderSystem/SceneDataManager.h>

#include <imgui.h>

namespace Editor {
    namespace {
        /// Colour of a label that says the light holds the role.
        constexpr ImVec4 HOLDER_LABEL_COLOR{0.45f, 0.85f, 0.45f, 1.0f};
        /// Colour of a warning: this light is flagged but does not cast.
        constexpr ImVec4 WARNING_COLOR{0.95f, 0.45f, 0.35f, 1.0f};
        /// Colour of a notice that points at another light.
        constexpr ImVec4 NOTICE_COLOR{0.90f, 0.75f, 0.35f, 1.0f};
        /// Colour of a notice that no shadow-casting light exists.
        constexpr ImVec4 INACTIVE_NOTICE_COLOR{0.6f, 0.6f, 0.6f, 1.0f};

        /**
         * @brief The light that currently holds the scene's shadow-caster role.
         *
         * @return The holder, or nullptr when no directional light casts shadows.
         */
        Engine::LightComponent *FindShadowHolder() {
            auto world = &Engine::MainClass::GetInstance()->GetSystem<Engine::WorldSystem>();
            return world != nullptr ? world->GetShadowCastingLight() : nullptr;
        }

        /// @brief GameObject name of a light, for the inspector's notices.
        const char *LightName(const Engine::LightComponent &light) {
            const auto *game_object = light.GetParentGameObject();
            return game_object != nullptr ? game_object->m_name.c_str() : "<unnamed light>";
        }
    } // namespace

    void LightComponentInspector::Inspect(Engine::Component &component) {
        auto &light = static_cast<Engine::LightComponent &>(component);

        ImGui::PushID("LightComponent");
        if (ImGui::TreeNodeEx("##header", ImGuiTreeNodeFlags_DefaultOpen, "<LightComponent>")) {
            int type = static_cast<int>(light.m_type);
            if (ImGui::Combo("Type", &type, "Directional\0Point\0Spot\0")) {
                light.m_type = static_cast<Engine::LightType>(type);
            }
            ImGui::ColorEdit3("Color", &light.m_color[0]);
            ImGui::DragFloat("Intensity", &light.m_intensity, 0.05f, 0.0f, 1000.0f);

            if (light.m_type != Engine::LightType::Spot) ImGui::Checkbox("Cast Shadow", &light.m_cast_shadow);
            if (light.m_type == Engine::LightType::Point) {
                ImGui::DragFloat("Range", &light.m_range, 0.05f, 0.01f, 10000.0f);
                const auto state =
                    Engine::MainClass::GetInstance()->GetSystem<Engine::WorldSystem>().GetLightState(light.GetHandle());
                using Admission = Engine::WorldSystem::LightAdmission;
                if (state.clamped) ImGui::TextColored(WARNING_COLOR, "Effective range %.2f", state.range);
                if (state.admission == Admission::Invalid)
                    ImGui::TextColored(WARNING_COLOR, "Invalid position or range");
                else if (state.admission == Admission::Overflow)
                    ImGui::TextColored(WARNING_COLOR, "Additional light limit reached");
                else if (!light.m_cast_shadow) ImGui::TextDisabled("Point shadows disabled");
                else if (state.shadow_overflow)
                    ImGui::TextColored(WARNING_COLOR, "Point shadow limit reached. Direct lighting only.");
                else if (state.projection_failed) ImGui::TextColored(WARNING_COLOR, "Invalid shadow projection");
                else if (state.shadow_slot >= 0)
                    ImGui::TextColored(HOLDER_LABEL_COLOR, "Point shadow slot %d", state.shadow_slot);
                else ImGui::TextDisabled("Waiting for scene update");
            } else if (light.m_type == Engine::LightType::Spot) {
                ImGui::TextDisabled("Spot lights are unsupported.");
            } else {
                Engine::LightComponent *holder = FindShadowHolder();
                const bool is_holder = holder == &light;
                if (is_holder) {
                    ImGui::TextColored(HOLDER_LABEL_COLOR, "This light is the scene's directional shadow caster.");
                } else if (holder != nullptr && light.m_cast_shadow) {
                    // The one-line warning for a flagged light that loses the role.
                    ImGui::TextColored(
                        WARNING_COLOR,
                        "Cast Shadow has no effect here: \"%s\" holds the shadow-caster role (it was created earlier).",
                        LightName(*holder)
                    );
                } else if (holder != nullptr) {
                    ImGui::TextColored(NOTICE_COLOR, "Directional shadows are cast by \"%s\".", LightName(*holder));
                } else {
                    ImGui::TextColored(INACTIVE_NOTICE_COLOR, "No directional light in this scene casts shadows.");
                }

                // Shadow settings are editable on the holder only. A non-holder keeps
                // its values, which apply again when the role comes back.
                ImGui::BeginDisabled(!is_holder);
                ImGui::DragFloat("Shadow distance", &light.m_shadow_distance, 0.5f, 0.001f, 10000.0f);
                int cascade_count = static_cast<int>(light.m_cascade_count);
                if (ImGui::SliderInt(
                        "Cascade count",
                        &cascade_count,
                        1,
                        static_cast<int>(Engine::RenderSystemState::SceneDataManager::MAX_SHADOW_CASCADES)
                    )) {
                    light.m_cascade_count = static_cast<uint32_t>(cascade_count);
                }
                ImGui::EndDisabled();
            }

            ImGui::TreePop();
        }
        ImGui::PopID();
    }
} // namespace Editor
