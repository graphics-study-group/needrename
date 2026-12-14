// The VM's call boundary, exercised the way the browser build uses it: a script
// catches its own error through `pcall`, and an error that escapes a callback is
// contained by the runtime instead of tearing down the loop.
//
// The browser preset compiles the same engine and VM code; this test runs the
// observable half of that smoke on the host, where the suite can assert it.

#include <SDL3/SDL.h>

#include <Asset/AssetManager/AssetManager.h>
#include <Framework/MainClass.h>
#include <Framework/Object/GameObject.h>
#include <Framework/World/Scene.h>
#include <Framework/World/WorldSystem.h>
#include <Script/Asset/ScriptAsset.h>
#include <Script/Component/ScriptComponent.h>
#include <Script/ScriptRuntime.h>

#include <cassert>
#include <iostream>
#include <string>

using namespace Engine;

namespace {
    int g_failures = 0;

    void Check(bool condition, const std::string &what) {
        if (!condition) {
            std::cerr << "script_pcall_test FAILED: " << what << std::endl;
            g_failures++;
        }
    }

    ScriptAsset *MakeScript(
        AssetManager &asset_manager, const std::string &name, const std::string &class_name, const std::string &source
    ) {
        auto *asset = asset_manager.CreateAsset<ScriptAsset>();
        asset->m_name = name;
        asset->m_class_name = class_name;
        asset->SetSource(source);
        asset->RefreshDeclarations();
        return asset;
    }

    // Catches through the VM's own pcall, then keeps running: the page-continues
    // behaviour of the browser smoke.
    const char *CATCHING_SOURCE = R"LUAU(
local Catching = {}

function Catching:OnStart()
    local ok, message = pcall(function()
        error("caught by the script")
    end)
    self.caught = (not ok) and tostring(message):find("caught by the script") ~= nil
    self.gameObject.m_name = tostring(self.caught)
end

function Catching:OnUpdate()
    -- The VM is still usable after a caught error.
    local ok = pcall(error, "caught again")
    self.updates = (self.updates or 0) + 1
    if not ok then
        self.gameObject.m_name = "alive:" .. tostring(self.updates)
    end
end

return Catching
)LUAU";

    // Raises out of every callback: the runtime must contain each one.
    const char *RAISING_SOURCE = R"LUAU(
local Raising = {}

function Raising:OnStart()
    error("start raises")
end

function Raising:OnUpdate()
    error("update raises")
end

return Raising
)LUAU";
} // namespace

int main() {
    SDL_Init(SDL_INIT_VIDEO);
    StartupOptions options{
        .resol_x = 1280,
        .resol_y = 720,
        .headless = true,
        .title = "Script Pcall Test",
    };
    auto main_class = MainClass::GetInstance();
    main_class->Initialize(&options, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_INFO);
    ScriptRuntime::Initialize();

    Scene &scene = main_class->GetSystem<WorldSystem>().GetMainSceneRef();
    AssetManager &asset_manager = main_class->GetSystem<AssetManager>();

    ScriptAsset *catching_asset = MakeScript(asset_manager, "catching", "Catching", CATCHING_SOURCE);
    GameObject &catching_object = scene.CreateGameObject();
    catching_object.m_name = "catching";
    ScriptComponent &catching = scene.CreateComponent<ScriptComponent>(catching_object);
    catching.m_script_asset = AssetRef(catching_asset);

    ScriptAsset *raising_asset = MakeScript(asset_manager, "raising", "Raising", RAISING_SOURCE);
    GameObject &raising_object = scene.CreateGameObject();
    raising_object.m_name = "raising";
    ScriptComponent &raising = scene.CreateComponent<ScriptComponent>(raising_object);
    raising.m_script_asset = AssetRef(raising_asset);

    scene.FlushCmdQueue();
    scene.ProcessEvents();

    Check(catching_object.m_name == "true", "a script catches its own error through the VM boundary");
    Check(catching.IsRunning(), "the catching instance stays enabled");
    Check(raising.IsDisabledByError(), "an escaping start error disables only that instance");

    for (int frame = 0; frame < 3; frame++) {
        scene.AddTickEvent();
        scene.ProcessEvents();
    }
    Check(catching_object.m_name == "alive:3", "the VM keeps running and the caught instances keep updating");
    Check(catching.IsRunning(), "the catching instance is still enabled after three frames");

    scene.Clear();
    scene.FlushCmdQueue();
    ScriptRuntime::Shutdown();

    if (g_failures != 0) {
        std::cerr << "script_pcall_test: " << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "script_pcall_test PASSED" << std::endl;
    return 0;
}
