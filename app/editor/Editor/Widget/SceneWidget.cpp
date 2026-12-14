#include "SceneWidget.h"
#include "Asset/AssetDatabase/AssetDatabase.h"

#include <Asset/AssetDatabase/FileSystemDatabase.h>
#include <Core/Functional/SDLWindow.h>
#include <Framework/MainClass.h>
#include <Framework/Scene/LevelAsset.h>
#include <Framework/Scene/SceneAsset.h>
#include <Framework/World/Scene.h>
#include <Framework/World/WorldSystem.h>
#include <Render/Pipeline/Renderer/Camera.h>
#include <Render/RenderSystem.h>
#include <Render/RenderSystem/CameraManager.h>
#include <Render/RenderSystem/FrameManager.h>
#include <Render/Resource/RenderTargetTexture.h>
#include <Render/UserInterface/GUISystem.h>

#include <AnnoRefl/serialization.h>
#include <SDL3/SDL.h>

namespace Editor {
    SceneWidget::SceneWidget(const std::string &name) : Widget(name) {
        m_camera.m_camera->m_display_id = 15u;
        Engine::MainClass::GetInstance()->GetSystem<Engine::RenderSystem>().GetCameraManager().RegisterCamera(
            m_camera.m_camera
        );
    }

    SceneWidget::~SceneWidget() {
    }

    void SceneWidget::Render() {
        float aspect_ratio = static_cast<float>(m_viewport_size.x) / static_cast<float>(m_viewport_size.y);
        m_camera.m_camera->set_aspect_ratio(aspect_ratio);
        if (aspect_ratio > 1.0f) {
            m_camera.m_camera->set_fov_vertical(m_camera_fov);
        } else {
            m_camera.m_camera->set_fov_horizontal(m_camera_fov);
        }

        if (ImGui::Begin(m_name.c_str())) {
            m_viewport_size = ImGui::GetContentRegionAvail();
            ImGui::Image(
                m_color_att_id,
                m_viewport_size,
                ImVec2(0, 0),
                ImVec2(m_viewport_size.x / m_texture_size.x, m_viewport_size.y / m_texture_size.y)
            );

            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ASSET_PATH")) {
                    const char *raw = static_cast<const char *>(payload->Data);
                    if (raw && raw[0] != '\0') {
                        try {
                            auto db = dynamic_cast<Engine::FileSystemDatabase *>(
                                &Engine::MainClass::GetInstance()->GetSystem<Engine::AssetDatabase>()
                            );
                            auto &scene =
                                Engine::MainClass::GetInstance()->GetSystem<Engine::WorldSystem>().GetMainSceneRef();
                            auto asset_ref = db->GetNewAssetRef(Engine::AssetPath(raw));
                            auto *scene_asset = asset_ref.as<Engine::SceneAsset>();
                            scene_asset->AddToScene(scene);
                            scene.FlushCmdQueue();
                            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Dropped SceneAsset added to scene from %s", raw);
                        } catch (const std::exception &e) {
                            SDL_LogWarn(
                                SDL_LOG_CATEGORY_APPLICATION,
                                "Dropped asset ignored on Scene widget (%s): %s",
                                raw,
                                e.what()
                            );
                        }
                    }
                }
                ImGui::EndDragDropTarget();
            }

            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                m_camera_control_on = true;
            }
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
                m_camera_control_on = false;
            }

            if (m_camera_control_on) {
                ImVec2 mouse_delta = ImGui::GetIO().MouseDelta;
                m_camera.RotateControl(mouse_delta.x, mouse_delta.y);
                float delta_forward = ImGui::IsKeyDown(ImGuiKey_W) * 1.0f - ImGui::IsKeyDown(ImGuiKey_S) * 1.0f;
                float delta_right = ImGui::IsKeyDown(ImGuiKey_D) * 1.0f - ImGui::IsKeyDown(ImGuiKey_A) * 1.0f;
                m_camera.MoveControl(delta_forward, delta_right);
                m_camera.m_camera->UpdateViewMatrix(m_camera.m_transform);
            }

            if (ImGui::IsWindowFocused() && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S)) {
                auto &adb = *dynamic_cast<Engine::FileSystemDatabase *>(
                    &Engine::MainClass::GetInstance()->GetSystem<Engine::AssetDatabase>()
                );
                auto level_asset =
                    adb.GetNewAssetRef(Engine::AssetPath{"res://default_level.asset"}).as<Engine::LevelAsset>();
                Engine::MainClass::GetInstance()->GetSystem<Engine::WorldSystem>().SaveLevelToAsset(*level_asset);
                AnnoRefl::Archive archive;
                archive.prepare_save();
                level_asset->save_asset_to_archive(archive);
                adb.SaveArchive(archive, adb.GetAssetPath(level_asset->GetGUID()));
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Save level to %s", "/default_level.asset");
            }
        }
        ImGui::End();
    }

    void SceneWidget::SetDisplayTexture(const Engine::RenderTargetTexture &texture) {
        // The GUI system owns what an image id means on the selected backend, so the widget does
        // not name a texture API itself: it asks for an id and releases the previous one.
        auto gui = Engine::MainClass::GetInstance()->TryGetSystem<Engine::GUISystem>();
        if (m_color_att_id != ImTextureID_Invalid) {
            gui->RemoveTexture(m_color_att_id);
            m_color_att_id = ImTextureID_Invalid;
        }
        m_color_att_id = gui->AddTexture(texture);
        m_texture_size =
            ImVec2(1.0f * texture.GetTextureDescription().width, 1.0f * texture.GetTextureDescription().height);
        SDL_LogInfo(
            SDL_LOG_CATEGORY_APPLICATION,
            "[SceneWidget::SetDisplayTexture] texture=%p size=(%u,%u) ds=%llu",
            static_cast<const void *>(&texture),
            texture.GetTextureDescription().width,
            texture.GetTextureDescription().height,
            static_cast<unsigned long long>(m_color_att_id)
        );
    }

    uint8_t SceneWidget::GetCameraIndex() const {
        return m_camera.m_camera->m_display_id;
    }
} // namespace Editor
