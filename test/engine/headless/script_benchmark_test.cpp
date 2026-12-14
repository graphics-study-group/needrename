// Headless benchmark for the script drive path. It reports numbers instead of
// asserting: the change documents the measured cost and the trigger that would make
// the component-driven dispatch worth revisiting.
//
// Two measurements:
//   - per-frame drive cost at several component counts (the tick event queue calling
//     every script component's OnUpdate once per frame),
//   - the cost of one reflection-proxy member read, the crossing that dominates a
//     script that touches engine state.

#include <SDL3/SDL.h>

#include <Asset/AssetManager/AssetManager.h>
#include <Framework/MainClass.h>
#include <Framework/Object/GameObject.h>
#include <Framework/World/Scene.h>
#include <Framework/World/WorldSystem.h>
#include <Script/Asset/ScriptAsset.h>
#include <Script/Component/ScriptComponent.h>
#include <Script/ScriptRuntime.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

using namespace Engine;

namespace {
    constexpr int FRAME_COUNT = 60;
    const std::vector<int> COMPONENT_COUNTS{100, 500, 1000, 2000};

    const char *EMPTY_UPDATE_SOURCE = R"LUAU(
local Counter = {}

function Counter:OnUpdate()
    self.updates = (self.update_count or 0) + 1
    self.update_count = self.updates
end

return Counter
)LUAU";

    // One proxy member read per loop iteration: the per-crossing cost.
    const char *PROXY_READ_SOURCE = R"LUAU(
local Reader = {}

Reader.Properties = {
    iterations = { kind = "number", default = 10000 },
}

function Reader:OnUpdate()
    local total = 0
    for _ = 1, self.iterations do
        if self.gameObject.m_name ~= nil then
            total = total + 1
        end
    end
    self.gameObject.m_name = tostring(total)
end

return Reader
)LUAU";

    ScriptAsset *MakeScript(AssetManager &asset_manager, const char *name, const char *class_name, const char *source) {
        auto *asset = asset_manager.CreateAsset<ScriptAsset>();
        asset->m_name = name;
        asset->m_class_name = class_name;
        asset->SetSource(source);
        asset->RefreshDeclarations();
        return asset;
    }

    double MillisecondsSince(const std::chrono::steady_clock::time_point &start) {
        const auto elapsed = std::chrono::steady_clock::now() - start;
        return std::chrono::duration<double, std::milli>(elapsed).count();
    }
} // namespace

int main() {
    SDL_Init(SDL_INIT_VIDEO);
    StartupOptions options{
        .resol_x = 1280,
        .resol_y = 720,
        .headless = true,
        .title = "Script Benchmark",
    };
    auto main_class = MainClass::GetInstance();
    main_class->Initialize(&options, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_WARN);
    ScriptRuntime::Initialize();

    Scene &scene = main_class->GetSystem<WorldSystem>().GetMainSceneRef();
    AssetManager &asset_manager = main_class->GetSystem<AssetManager>();
    ScriptAsset *counter_asset = MakeScript(asset_manager, "counter", "Counter", EMPTY_UPDATE_SOURCE);

    std::printf("# Script drive cost (headless)\n");
    std::printf("# components, frames, total_ms, us_per_component_frame\n");
    for (const int component_count : COMPONENT_COUNTS) {
        std::vector<ScriptComponent *> components{};
        components.reserve(static_cast<size_t>(component_count));
        for (int i = 0; i < component_count; i++) {
            GameObject &game_object = scene.CreateGameObject();
            game_object.m_name = "script-" + std::to_string(i);
            ScriptComponent &component = scene.CreateComponent<ScriptComponent>(game_object);
            component.m_script_asset = AssetRef(counter_asset);
            components.push_back(&component);
        }
        scene.FlushCmdQueue();
        scene.ProcessEvents();

        // Warm up: the first frame pays matatable/member binding.
        scene.AddTickEvent();
        scene.ProcessEvents();

        const auto start = std::chrono::steady_clock::now();
        for (int frame = 0; frame < FRAME_COUNT; frame++) {
            scene.AddTickEvent();
            scene.ProcessEvents();
        }
        const double total_ms = MillisecondsSince(start);
        const double per_component_frame_us = total_ms * 1000.0 / (static_cast<double>(component_count) * FRAME_COUNT);
        std::printf("%d, %d, %.3f, %.3f\n", component_count, FRAME_COUNT, total_ms, per_component_frame_us);

        // Tear down this batch before the next one so the scene does not grow.
        for (const auto &game_object : scene.GetGameObjects()) {
            scene.RemoveGameObject(game_object->GetHandle());
        }
        scene.FlushCmdQueue();
        scene.ProcessEvents();
    }

    std::printf("\n# Reflection-proxy member read\n");
    std::printf("# iterations, total_ms, us_per_crossing\n");
    {
        ScriptAsset *reader_asset = MakeScript(asset_manager, "reader", "Reader", PROXY_READ_SOURCE);
        GameObject &game_object = scene.CreateGameObject();
        game_object.m_name = "reader";
        ScriptComponent &reader = scene.CreateComponent<ScriptComponent>(game_object);
        reader.m_script_asset = AssetRef(reader_asset);
        reader.m_properties.Set("iterations", ScriptPropertyValue::MakeNumber(100000));
        scene.FlushCmdQueue();
        scene.ProcessEvents();

        ScriptRuntime &runtime = ScriptRuntime::GetInstance();
        runtime.ResetProxyCrossingCount();
        const auto start = std::chrono::steady_clock::now();
        scene.AddTickEvent();
        scene.ProcessEvents();
        const double total_ms = MillisecondsSince(start);
        const uint64_t crossings = runtime.GetProxyCrossingCount();
        const double per_crossing_us = crossings == 0 ? 0.0 : total_ms * 1000.0 / static_cast<double>(crossings);
        std::printf("%llu, %.3f, %.3f\n", static_cast<unsigned long long>(crossings), total_ms, per_crossing_us);
    }

    scene.Clear();
    scene.FlushCmdQueue();
    ScriptRuntime::Shutdown();
    std::printf("\nscript_benchmark_test done\n");
    return 0;
}
