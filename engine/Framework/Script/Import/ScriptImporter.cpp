#include "ScriptImporter.h"

#include "Script/Asset/ScriptAsset.h"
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
        /// @brief The extension this module imports.
        constexpr const char *SCRIPT_EXTENSION = ".luau";
    } // namespace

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

        auto *asset = runtime.asset_manager->CreateAsset<ScriptAsset>();
        const std::string name = detail::import_shared::SanitizeAssetName(resource_path.stem().string());
        asset->m_name = name;
        // The class name defaults to the file name, so a scene that only records the
        // asset still reports a stable name to `Invoke` and the inspector.
        asset->m_class_name = name;
        asset->SetSource(buffer.str());

        // Persist first: the asset's project path is what a relative `require` inside
        // it resolves against, and the database only knows it once it is registered.
        detail::import_shared::SaveAsset(*database, *asset, path_in_project, name);

        // Then compile through the VM, so a broken script is reported at import time.
        std::string error;
        if (!CompileScriptSource(asset->GetSource(), name, error)) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "[script] imported script %s does not compile", name.c_str());
        }
    }

    void Register() {
        Importer::RegisterImportHandler(
            SCRIPT_EXTENSION,
            [](const std::filesystem::path &resource_path, const std::filesystem::path &path_in_project) {
                ImportScriptResource(resource_path, path_in_project);
            }
        );
    }
} // namespace Engine::ScriptImporter
