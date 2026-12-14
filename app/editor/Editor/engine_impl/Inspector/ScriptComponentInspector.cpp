#include "ScriptComponentInspector.h"

#include <Framework/Object/GameObject.h>
#include <Framework/Script/Component/ScriptComponent.h>

#include <imgui.h>

#include <cstring>

namespace Editor {
    namespace {
        constexpr ImVec4 ERROR_COLOR{0.95f, 0.45f, 0.35f, 1.0f};
        constexpr ImVec4 NOTICE_COLOR{0.6f, 0.6f, 0.6f, 1.0f};

        /// @brief Edit one string value in place; returns true when it changed.
        bool EditString(const char *label, const std::string &value, std::string &edited) {
            char buffer[256]{};
            std::strncpy(buffer, value.c_str(), sizeof(buffer) - 1);
            if (ImGui::InputText(label, buffer, sizeof(buffer))) {
                edited = buffer;
                return true;
            }
            return false;
        }

        /**
         * @brief The value to show for one declaration.
         *
         * The bag wins when it holds a value; otherwise the class default is shown, so
         * the inspector always states what the instance is running with.
         */
        const Engine::ScriptPropertyValue &DisplayedValue(
            const Engine::ScriptComponent &component, const Engine::ScriptPropertyDeclaration &declaration
        ) {
            if (const auto *stored = component.m_properties.Find(declaration.name)) {
                return *stored;
            }
            return declaration.default_value;
        }
    } // namespace

    void ScriptComponentInspector::Inspect(Engine::Component &component) {
        auto &script = static_cast<Engine::ScriptComponent &>(component);

        ImGui::PushID("ScriptComponent");
        if (ImGui::TreeNodeEx("##header", ImGuiTreeNodeFlags_DefaultOpen, "<ScriptComponent>")) {
            const auto &class_name = script.GetScriptClassName();
            if (class_name.empty()) {
                ImGui::TextColored(NOTICE_COLOR, "No script assigned.");
            } else {
                ImGui::Text("Class: %s", class_name.c_str());
            }
            if (script.m_script_asset.IsValid()) {
                ImGui::TextDisabled("Asset: %s", script.m_script_asset.GetGUID().string().c_str());
            } else {
                ImGui::TextColored(NOTICE_COLOR, "Assign a script asset through the scene data.");
            }
            if (script.IsDisabledByError()) {
                ImGui::TextColored(ERROR_COLOR, "Disarmed by a script error; reload the scene to retry.");
            }

            const auto &declarations = script.GetDeclaredProperties();
            if (declarations.empty()) {
                ImGui::TextDisabled("The script declares no properties.");
            }

            for (const auto &declaration : declarations) {
                const auto &value = DisplayedValue(script, declaration);
                bool changed = false;
                Engine::ScriptPropertyValue edited{};

                ImGui::PushID(declaration.name.c_str());
                switch (declaration.kind) {
                case Engine::ScriptPropertyValue::Kind::Number: {
                    double number = value.number;
                    if (ImGui::InputDouble(declaration.name.c_str(), &number, 0.1, 1.0, "%.3f")) {
                        edited = Engine::ScriptPropertyValue::MakeNumber(number);
                        changed = true;
                    }
                    break;
                }
                case Engine::ScriptPropertyValue::Kind::String: {
                    std::string text{};
                    if (EditString(declaration.name.c_str(), value.text, text)) {
                        edited = Engine::ScriptPropertyValue::MakeString(std::move(text));
                        changed = true;
                    }
                    break;
                }
                case Engine::ScriptPropertyValue::Kind::Bool: {
                    bool boolean = value.boolean;
                    if (ImGui::Checkbox(declaration.name.c_str(), &boolean)) {
                        edited = Engine::ScriptPropertyValue::MakeBool(boolean);
                        changed = true;
                    }
                    break;
                }
                case Engine::ScriptPropertyValue::Kind::Vector: {
                    float vector[3]{value.vector.x, value.vector.y, value.vector.z};
                    if (ImGui::DragFloat3(declaration.name.c_str(), vector, 0.01f)) {
                        edited = Engine::ScriptPropertyValue::MakeVector({vector[0], vector[1], vector[2]});
                        changed = true;
                    }
                    break;
                }
                case Engine::ScriptPropertyValue::Kind::Enum: {
                    // The value set lives in the reflected enum type; a free-text entry
                    // keeps the inspector honest instead of inventing a combo of names.
                    std::string text{};
                    if (EditString(declaration.name.c_str(), value.text, text)) {
                        edited = Engine::ScriptPropertyValue::MakeEnum(std::move(text));
                        changed = true;
                    }
                    break;
                }
                case Engine::ScriptPropertyValue::Kind::Asset:
                    ImGui::Text("%s: asset %s", declaration.name.c_str(), value.asset.string().c_str());
                    break;
                case Engine::ScriptPropertyValue::Kind::ObjectHandle:
                    ImGui::Text("%s: object %u", declaration.name.c_str(), value.object.GetID());
                    break;
                case Engine::ScriptPropertyValue::Kind::ComponentHandle:
                    ImGui::Text("%s: component %u", declaration.name.c_str(), value.component.GetID());
                    break;
                case Engine::ScriptPropertyValue::Kind::None:
                default:
                    ImGui::TextColored(ERROR_COLOR, "%s: unsupported property kind", declaration.name.c_str());
                    break;
                }

                if (changed && !script.SetProperty(declaration.name, edited)) {
                    ImGui::TextColored(ERROR_COLOR, "The value was rejected by the script.");
                }
                ImGui::PopID();
            }

            ImGui::TreePop();
        }
        ImGui::PopID();
    }
} // namespace Editor
