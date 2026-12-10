#ifndef FRAMEWORK_IMPORT_IMPORTER_INCLUDED
#define FRAMEWORK_IMPORT_IMPORTER_INCLUDED

#include "Framework/framework_export.h"
#include <filesystem>
#include <functional>
#include <string>

namespace Engine::Importer {
    /**
     * @brief A handler that turns one external file into project assets.
     *
     * @param resourcePath The file to import.
     * @param path_in_project The project folder the assets belong in.
     */
    using ImportHandler = std::function<void(const std::filesystem::path &, const std::filesystem::path &)>;

    /**
     * @brief Teach the importer one more file extension.
     *
     * The engine's own formats (.obj, .gltf, .urdf) are built in. A module that
     * owns an asset kind registers its handler here at bootstrap instead, so this
     * header and the framework DLL never depend on the modules above them.
     *
     * @param extension The extension to claim, with its dot (".luau").
     * @param handler The handler to run for that extension.
     */
    FRAMEWORK_API void RegisterImportHandler(std::string extension, ImportHandler handler);

    /// @brief Load an external resource, copy to the project asset directory.
    /// @param resourcePath Path to the external resource
    /// @param path_in_project Path to the output asset file
    FRAMEWORK_API void ImportExternalResource(
        std::filesystem::path resourcePath, std::filesystem::path path_in_project
    );
} // namespace Engine::Importer

#endif // FRAMEWORK_IMPORT_IMPORTER_INCLUDED
