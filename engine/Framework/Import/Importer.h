#ifndef FRAMEWORK_IMPORT_IMPORTER_INCLUDED
#define FRAMEWORK_IMPORT_IMPORTER_INCLUDED

#include "Framework/framework_export.h"
#include <filesystem>
#include <functional>
#include <string>

namespace Engine::Importer {
    /** @brief Imports a source file into a project folder. */
    using ImportHandler = std::function<void(const std::filesystem::path &, const std::filesystem::path &)>;

    /**
     * @brief Register an asset importer by file extension.
     *
     * @param extension File extension including the leading dot.
     * @param handler Import callback for matching files.
     */
    FRAMEWORK_API void RegisterImportHandler(std::string extension, ImportHandler handler);

    /**
     * @brief Import an external resource into the project.
     *
     * @param resourcePath Source file.
     * @param path_in_project Destination folder in the project.
     */
    FRAMEWORK_API void ImportExternalResource(
        std::filesystem::path resourcePath, std::filesystem::path path_in_project
    );
} // namespace Engine::Importer

#endif // FRAMEWORK_IMPORT_IMPORTER_INCLUDED
