// Headless exercise of script assets: importing a `.luau` file, the database
// round-trip, scene save/load restoring the reference and the property values, and
// `require` caching across two components.

#include <SDL3/SDL.h>

#include <Asset/AssetDatabase/AssetPath.h>
#include <Asset/AssetDatabase/FileSystemDatabase.h>
#include <Asset/AssetManager/AssetManager.h>
#include <Asset/AssetRuntime.h>
#include <Framework/Import/Importer.h>
#include <Framework/MainClass.h>
#include <Framework/Object/GameObject.h>
#include <Framework/Scene/SceneAsset.h>
#include <Framework/Script/Component/ScriptComponent.h>
#include <Framework/Script/ScriptRuntime.h>
#include <Framework/World/Scene.h>
#include <Framework/World/WorldSystem.h>
#include <Script/Asset/ScriptAsset.h>

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace Engine;

namespace {
    int g_failures = 0;

    void Check(bool condition, const std::string &what) {
        if (!condition) {
            std::cerr << "script_asset_test FAILED: " << what << std::endl;
            g_failures++;
        }
    }

    void WriteFile(const std::filesystem::path &path, const std::string &text) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::binary);
        file << text;
    }

    const char *PROBE_SOURCE = R"LUAU(
local Probe = {}

Probe.Properties = {
    speed = { kind = "number", default = 1 },
    label = { kind = "string", default = "default" },
}

function Probe:OnStart()
    self.gameObject.m_name = self.label .. "|" .. tostring(self.speed)
end

return Probe
)LUAU";

    const char *HELPER_SOURCE = R"LUAU(
-- A module body runs once per VM per asset: the identity below is created here.
return { id = {} }
)LUAU";

    const char *MAIN_SOURCE = R"LUAU(
local relative = require("./helper")
local absolute = require("res://scripts/helper")

local Main = {}

function Main:OnStart()
    if relative == absolute and relative.id == absolute.id then
        self.gameObject.m_name = "shared"
    else
        self.gameObject.m_name = "distinct"
    end
end

return Main
)LUAU";
} // namespace

int main() {
    SDL_Init(SDL_INIT_VIDEO);
    StartupOptions options{
        .resol_x = 1280,
        .resol_y = 720,
        .headless = true,
        .title = "Script Asset Test",
    };
    auto main_class = MainClass::GetInstance();
    main_class->Initialize(&options, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_INFO);

    // A scratch project: the importer persists into whatever database the runtime
    // names, so pointing that at a temp directory keeps the build tree clean.
    const std::filesystem::path project_dir = std::filesystem::temp_directory_path() / "needrename_script_asset_test";
    std::filesystem::remove_all(project_dir);
    std::filesystem::create_directories(project_dir);

    FileSystemDatabase database;
    database.RegisterScheme(AssetPath::k_scheme_res, project_dir);
    AssetManager asset_manager;
    SetAssetRuntime({&asset_manager, &database});

    const std::filesystem::path source_dir = project_dir / "incoming";
    WriteFile(source_dir / "probe.luau", PROBE_SOURCE);
    WriteFile(source_dir / "helper.luau", HELPER_SOURCE);
    WriteFile(source_dir / "main.luau", MAIN_SOURCE);

    Importer::ImportExternalResource(source_dir / "probe.luau", "scripts");
    Importer::ImportExternalResource(source_dir / "helper.luau", "scripts");
    Importer::ImportExternalResource(source_dir / "main.luau", "scripts");

    const auto probe_guid = database.GetGUID(AssetPath{"res://scripts/probe.asset"});
    const auto helper_guid = database.GetGUID(AssetPath{"res://scripts/helper.asset"});
    Check(probe_guid.has_value(), "the imported script is registered through the database");
    Check(helper_guid.has_value(), "the required module is registered through the database");

    // Reloading compiles: the source comes back from the sidecar and the class
    // declarations come back from executing it.
    auto *probe_asset = dynamic_cast<ScriptAsset *>(asset_manager.LoadAssetImmediately(*probe_guid));
    Check(probe_asset != nullptr, "the imported asset loads as a ScriptAsset");
    if (probe_asset != nullptr) {
        Check(!probe_asset->GetSource().empty(), "the source restores from the sidecar");
        Check(probe_asset->m_class_name == "probe", "the class name defaults to the file stem");
        Check(
            main_class->GetSystem<ScriptRuntime>().Properties(*probe_asset).size() == 2,
            "the declarations survive the reload"
        );
    }

    Scene &scene = main_class->GetSystem<WorldSystem>().GetMainSceneRef();

    // --- scene save/load restores the reference and the tuned values ---
    GameObject &object = scene.CreateGameObject();
    object.m_name = "authored";
    ScriptComponent &component = scene.CreateComponent<ScriptComponent>(object);
    component.m_script_asset = AssetRef(probe_asset);
    component.m_properties.Set("label", ScriptPropertyValue::MakeString("tuned"));
    component.m_properties.Set("speed", ScriptPropertyValue::MakeNumber(7));
    const ComponentHandle original_handle = component.GetHandle();
    scene.FlushCmdQueue();
    scene.ProcessEvents();
    Check(object.m_name == "tuned|7", "the instance starts from the stored values");

    SceneAsset scene_asset;
    scene_asset.SaveFromScene(scene);

    scene.Clear();
    scene.FlushCmdQueue();
    scene_asset.AddToScene(scene);
    scene.FlushCmdQueue();
    scene.ProcessEvents();

    GameObject *restored_object = nullptr;
    ScriptComponent *restored_component = nullptr;
    for (const auto &candidate : scene.GetGameObjects()) {
        if (candidate->m_name == "tuned|7") {
            restored_object = candidate.get();
        }
    }
    for (const auto &candidate : scene.GetComponents()) {
        if (dynamic_cast<ScriptComponent *>(candidate.get()) != nullptr) {
            restored_component = static_cast<ScriptComponent *>(candidate.get());
        }
    }
    Check(restored_object != nullptr, "the loaded scene's script instance started from the restored values");
    Check(restored_component != nullptr, "the loaded scene holds a script component");
    if (restored_component != nullptr) {
        Check(restored_component->GetHandle() != original_handle, "the component is a new object after the load");
        Check(restored_component->m_script_asset.GetGUID() == *probe_guid, "the asset reference restores by GUID");
        Check(restored_component->IsRunning(), "the restored instance is running");
    }

    // --- require: one module per asset per VM, both spellings ---
    const auto main_guid = database.GetGUID(AssetPath{"res://scripts/main.asset"});
    Check(main_guid.has_value(), "the requiring script imported");
    auto *main_asset = dynamic_cast<ScriptAsset *>(asset_manager.LoadAssetImmediately(*main_guid));
    Check(main_asset != nullptr, "the requiring script loads");

    GameObject &requiring_object = scene.CreateGameObject();
    requiring_object.m_name = "requiring";
    ScriptComponent &requiring = scene.CreateComponent<ScriptComponent>(requiring_object);
    requiring.m_script_asset = AssetRef(main_asset);
    scene.FlushCmdQueue();
    scene.ProcessEvents();
    Check(requiring_object.m_name == "shared", "two requires of the same module share one execution");

    scene.Clear();
    scene.FlushCmdQueue();
    std::filesystem::remove_all(project_dir);

    if (g_failures != 0) {
        std::cerr << "script_asset_test: " << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "script_asset_test PASSED" << std::endl;
    return 0;
}
