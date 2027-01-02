#include <Asset/AssetDatabase/AssetDatabase.h>
#include <Framework/Component/RenderComponent/LightComponent.h>
#include <Framework/Component/RenderComponent/StaticMeshComponent.h>
#include <Framework/MainClass.h>
#include <Framework/Object/GameObject.h>
#include <Framework/World/Scene.h>
#include <Framework/World/WorldSystem.h>
#include <PhysicsApp.h>
#include <string_view>
#include <vector>

#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace AppPhysics;

namespace {
    int g_failures = 0;

    void Check(bool cond, const char *what) {
        if (!cond) {
            std::cerr << "FAIL: " << what << std::endl;
            g_failures++;
        }
    }

    template <typename Fn>
    bool ThrowsLogic(Fn fn) {
        try {
            fn();
        } catch (const std::logic_error &) {
            return true;
        } catch (...) {
            return false;
        }
        return false;
    }
} // namespace

int main(int argc, char **argv) {
    constexpr uint32_t kWidth = 256;
    constexpr uint32_t kHeight = 256;

    CreateInfo info{};
    info.mode = AppMode::Offscreen;
    info.resol_x = kWidth;
    info.resol_y = kHeight;

    auto app = PhysicsApp::Create(info);

    // Build a visible scene: body + light over the sky.
    app->AddBox(
        {.position = {0.0f, 0.0f, -0.5f},
         .half_extents = {5.0f, 5.0f, 0.5f},
         .mass = 0.0f,
         .kinematic = true,
         .color = "yellow"}
    );
    app->SetCameraPose({0, -5, 2}, {0, 0, 1});
    app->AddSphere({.position = {0.0f, 0.0f, 1.5f}, .radius = 0.5f, .mass = 1.0f, .color = "green"});
    app->AddDirectionalLight({.direction = {0.0f, 0.0f, -1.0f}, .intensity = 1.5f});
    auto host = Engine::MainClass::GetInstance();
    if (argc > 1 && std::string_view(argv[1]) == "--deferred") {
        auto script = host->GetSystem<Engine::AssetDatabase>().GetNewAssetRef(
            Engine::AssetPath{"builtin://pipeline/deferred_pipeline.asset"}
        );
        if (!host->InstallPipelineScript(script)) return 1;
    }
    auto &scene = host->GetSystem<Engine::WorldSystem>().GetMainSceneRef();
    auto &lamp = scene.CreateGameObject();
    lamp.GetTransformRef().SetPosition({-2, 0, 4});
    auto &point = scene.CreateComponent<Engine::LightComponent>(lamp);
    point.m_type = Engine::LightType::Point;
    point.m_intensity = 14;
    auto *selected = host->GetRenderGraph();
    app->CommitScene();
    Check(app->IsPaused(), "commit starts paused");
    Check(host->HasRenderGraph() && (!selected || selected == host->GetRenderGraph()), "host graph after commit");

    bool offset_child = false;
    for (auto &component : scene.GetComponents()) {
        if (auto *mesh = dynamic_cast<Engine::StaticMeshComponent *>(component.get())) {
            auto &pose = mesh->GetParentGameObject()->GetTransformRef();
            if (pose.GetScale().x == 0.5f) {
                pose.SetPosition({0.2f, 0, 0});
                offset_child = true;
            }
        }
    }
    Check(offset_child, "offset the sphere mesh independently of its GPU parent");
    // GetRenderOutput while disabled throws.
    Check(ThrowsLogic([&] { (void)app->GetRenderOutput(); }), "GetRenderOutput while disabled throws");

    // Enable readback and render.
    app->SetRenderReadbackEnabled(true);

    // No frame captured yet -> still throws.
    Check(ThrowsLogic([&] { (void)app->GetRenderOutput(); }), "GetRenderOutput before any capture throws");

    app->RenderNextFrame();
    RenderOutput out = app->GetRenderOutput();
    Check(out.pixels != nullptr, "pixels non-null");
    Check(out.width == kWidth && out.height == kHeight, "output dimensions match present extent");

    // Pixels are not all zero (sky + scene render).
    const auto *px = static_cast<const uint8_t *>(out.pixels);
    size_t nonzero = 0;
    for (size_t i = 0; i < size_t(kWidth) * kHeight * 4u; i++) {
        if (px[i] != 0) {
            nonzero++;
        }
    }
    Check(nonzero > 0, "pixels not all zero");

    // Second frame advances frame_id monotonically.
    uint64_t first_id = out.frame_id;
    std::vector<uint8_t> initial(px, px + size_t(kWidth) * kHeight * 4u);
    auto shadow_mask = [&](const std::vector<uint8_t> &shaded) {
        point.m_cast_shadow = false;
        app->RenderNextFrame();
        const auto *lit = static_cast<const uint8_t *>(app->GetRenderOutput().pixels);
        std::vector<size_t> mask;
        for (size_t i = 0; i < shaded.size(); i += 4)
            if (int(lit[i]) - int(shaded[i]) > 8 && int(lit[i + 1]) - int(shaded[i + 1]) > 8) mask.push_back(i / 4);
        point.m_cast_shadow = true;
        return mask;
    };
    auto before = shadow_mask(initial);
    Check(!before.empty(), "offset sphere casts a point shadow on the floor");
    for (int i = 0; i < 10; ++i) app->Step();
    app->RenderNextFrame();
    RenderOutput out2 = app->GetRenderOutput();
    Check(std::memcmp(initial.data(), out2.pixels, initial.size()) != 0, "gravity moves the visible body");
    Check(out2.frame_id > first_id, "frame_id increases across frames");
    Check(out2.width == kWidth && out2.height == kHeight, "dimensions stable");

    // Optional pair of tightly packed frames for comparing separate host starts.
    if (argc == 4 && std::string_view(argv[2]) == "--capture") {
        std::ofstream output(argv[3], std::ios::binary);
        output.write(reinterpret_cast<const char *>(initial.data()), initial.size());
        output.write(static_cast<const char *>(out2.pixels), initial.size());
        Check(bool(output), "save initial and moving frames");
    }

    const auto *moving = static_cast<const uint8_t *>(out2.pixels);
    auto after = shadow_mask(std::vector<uint8_t>(moving, moving + initial.size()));
    Check(!after.empty() && before != after, "point shadow tracks GPU motion");
    // No window close -> never quit.
    Check(!app->ShouldQuit(), "ShouldQuit false in offscreen mode");

    if (g_failures == 0) {
        std::cout << "physics_app_offscreen_test PASSED." << std::endl;
        return 0;
    }
    std::cerr << "physics_app_offscreen_test FAILED (" << g_failures << " failures)." << std::endl;
    return 1;
}
