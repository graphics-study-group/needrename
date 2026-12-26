#ifndef SCRIPT_IMPORT_SCRIPTIMPORTER_INCLUDED
#define SCRIPT_IMPORT_SCRIPTIMPORTER_INCLUDED

#include "Framework/framework_export.h"

#include <filesystem>

namespace Engine::ScriptImporter {
    /** @brief Register the .luau importer during Framework startup. */
    FRAMEWORK_API void Register();

    /**
     * @brief Import a Luau source file as a ScriptAsset.
     *
     * @param resource_path Source file.
     * @param path_in_project Destination folder in the project.
     */
    FRAMEWORK_API void ImportScriptResource(
        const std::filesystem::path &resource_path, const std::filesystem::path &path_in_project
    );
} // namespace Engine::ScriptImporter

#endif // SCRIPT_IMPORT_SCRIPTIMPORTER_INCLUDED
