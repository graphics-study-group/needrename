#include "ScriptImporter.h"

#include "Framework/Script/Asset/ScriptAsset.h"
#include <Script/ScriptSystem.h>

#include <Asset/AssetDatabase/FileSystemDatabase.h>
#include <Asset/AssetManager/AssetManager.h>
#include <Asset/AssetRuntime.h>
#include <Framework/Import/ImportSharedUtil.h>
#include <Framework/Import/Importer.h>

#include <SDL3/SDL.h>

#include <fstream>
#include <sstream>
#include <stdexcept>

namespace Engine::ScriptImporter {
    namespace {
        constexpr const char *SCRIPT_EXTENSION = ".luau";
    } // namespace

    /** @brief Import a Luau asset and report compilation errors. */
    void ImportScriptResource(
        const std::filesystem::path &resource_path, const std::filesystem::path &path_in_project
    ) {
        auto &runtime = GetAssetRuntime();
        auto *database = dynamic_cast<FileSystemDatabase *>(runtime.asset_database);
        if (database == nullptr || runtime.asset_manager == nullptr) {
            throw std::runtime_error("ImportScriptResource: the asset runtime is not a file-system project");
        }

        std::ifstream file(resource_path, std::ios::binary);
        if (!file.is_open()) {
            throw std::runtime_error("ImportScriptResource: cannot open " + resource_path.string());
        }
        std::ostringstream buffer;
        buffer << file.rdbuf();

        const std::string name = detail::import_shared::SanitizeAssetName(resource_path.stem().string());
        // Reimport updates the existing identity so component references remain valid.
        const auto path = detail::import_shared::MakeAssetPath(path_in_project, name);
        AssetRef existing;
        ScriptAsset *asset = nullptr;
        if (database->GetGUID(path)) {
            existing = database->GetNewAssetRef(path);
            asset = existing.as<ScriptAsset>();
            if (!asset) throw std::runtime_error("Script import conflicts with another asset");
        } else {
            asset = runtime.asset_manager->CreateAsset<ScriptAsset>();
        }
        asset->m_name = name;
        asset->m_class_name = name;
        asset->SetSource(buffer.str());

        detail::import_shared::SaveAsset(*database, *asset, path_in_project, name);

        std::string error;
        if (!CompileScriptSource(asset->GetSource(), name, error)) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "[script] imported script %s does not compile", name.c_str());
        }
    }

    /** @brief Register the importer for Luau source files. */
    void Register() {
        Importer::RegisterImportHandler(
            SCRIPT_EXTENSION,
            [](const std::filesystem::path &resource_path, const std::filesystem::path &path_in_project) {
                ImportScriptResource(resource_path, path_in_project);
            }
        );
    }
} // namespace Engine::ScriptImporter
