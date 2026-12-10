#include "Importer.h"
#include "GltfLoader.h"
#include "ObjLoader.h"
#include <Framework/Import/UrdfLoader.h>
#include <algorithm>
#include <cctype>
#include <memory>
#include <unordered_map>

namespace Engine::Importer {
    namespace {
        /// @brief Import handlers registered by the modules that own an asset kind.
        std::unordered_map<std::string, ImportHandler> &Handlers() {
            static std::unordered_map<std::string, ImportHandler> handlers{};
            return handlers;
        }
    } // namespace

    void RegisterImportHandler(std::string extension, ImportHandler handler) {
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char ch) {
            return static_cast<char>(std::tolower(ch));
        });
        Handlers()[std::move(extension)] = std::move(handler);
    }

    void ImportExternalResource(std::filesystem::path resourcePath, std::filesystem::path path_in_project) {
        std::string extension = resourcePath.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char ch) {
            return static_cast<char>(std::tolower(ch));
        });

        const auto registered = Handlers().find(extension);
        if (registered != Handlers().end()) {
            registered->second(resourcePath, path_in_project);
            return;
        }

        if (extension == ".obj") {
            auto loader = std::make_unique<ObjLoader>();
            loader->LoadObjResource(resourcePath, path_in_project);
        } else if (extension == ".gltf" || extension == ".glb") {
            auto loader = std::make_unique<GltfLoader>();
            loader->LoadGltfResource(resourcePath, path_in_project);
        } else if (extension == ".urdf") {
            auto loader = std::make_unique<UrdfLoader>();
            loader->LoadUrdfResource(resourcePath, path_in_project);
        } else {
            throw std::runtime_error("Unsupported file format: " + extension);
        }
    }
} // namespace Engine::Importer
