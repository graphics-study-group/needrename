#ifndef SCRIPT_IMPORT_SCRIPTIMPORTER_INCLUDED
#define SCRIPT_IMPORT_SCRIPTIMPORTER_INCLUDED

#include "Framework/framework_export.h"

#include <filesystem>

namespace Engine::ScriptImporter {
    /**
     * @brief Teach the resource importer about `.luau` files.
     *
     * Registered by the runtime's bootstrap: a script asset is a project asset, and
     * the importer lives in the framework, which does not link this module.
     */
    FRAMEWORK_API void Register();

    /**
     * @brief Import one `.luau` file as a `ScriptAsset` in the project.
     *
     * Reads the source into the asset's sidecar and persists it through the asset
     * database, which assigns the GUID the scene data will refer to.
     *
     * @param resource_path The script file to import.
     * @param path_in_project The project folder the asset belongs in.
     */
    FRAMEWORK_API void ImportScriptResource(
        const std::filesystem::path &resource_path, const std::filesystem::path &path_in_project
    );
} // namespace Engine::ScriptImporter

#endif // SCRIPT_IMPORT_SCRIPTIMPORTER_INCLUDED
