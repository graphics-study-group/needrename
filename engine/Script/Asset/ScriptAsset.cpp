#include "ScriptAsset.h"

#include "Script/ScriptRuntime.h"

#include <AnnoRefl/serialization.h>
#include <SDL3/SDL.h>

#include <cstring>

namespace Engine {
    namespace {
        /// @brief The extra-data key naming the source sidecar.
        constexpr const char *SOURCE_EXTRA_DATA_KEY = "source_extra_data_id";
        /// @brief The sidecar extension: the human-authored form, not a compiled one.
        constexpr const char *SOURCE_SIDECAR_EXTENSION = ".luau";
    } // namespace

    void ScriptAsset::SetSource(std::string source) {
        m_source = std::move(source);
    }

    const std::string &ScriptAsset::GetSource() const noexcept {
        return m_source;
    }

    const std::vector<ScriptPropertyDeclaration> &ScriptAsset::GetDeclaredProperties() const noexcept {
        return m_declared_properties;
    }

    bool ScriptAsset::RefreshDeclarations() {
        m_declared_properties.clear();
        if (m_source.empty()) {
            return true;
        }

        auto *runtime = ScriptRuntime::TryGetInstance();
        if (runtime == nullptr) {
            // No VM yet: nothing executes before the runtime is initialized, and the
            // declarations are read again when the script is instantiated.
            return true;
        }
        return runtime->ReadPropertyDeclarations(*this, m_declared_properties);
    }

    void ScriptAsset::save_asset_to_archive(AnnoRefl::Archive &archive) const {
        auto &json = *archive.m_cursor;
        const size_t source_extra_data_id = archive.create_new_extra_data_buffer(SOURCE_SIDECAR_EXTENSION);
        json[SOURCE_EXTRA_DATA_KEY] = source_extra_data_id;

        auto &data = archive.m_context->extra_data[source_extra_data_id];
        data.assign(
            reinterpret_cast<const std::byte *>(m_source.data()),
            reinterpret_cast<const std::byte *>(m_source.data()) + m_source.size()
        );

        Asset::save_asset_to_archive(archive);
    }

    void ScriptAsset::load_asset_from_archive(AnnoRefl::Archive &archive) {
        Asset::load_asset_from_archive(archive);
        auto &json = *archive.m_cursor;

        m_source.clear();
        if (json.contains(SOURCE_EXTRA_DATA_KEY)) {
            const size_t id = json[SOURCE_EXTRA_DATA_KEY].get<size_t>();
            if (id < archive.m_context->extra_data.size()) {
                const auto &data = archive.m_context->extra_data[id];
                m_source.assign(reinterpret_cast<const char *>(data.data()), data.size());
            }
        }
        if (m_source.empty()) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "[script] asset %s carries no script source", m_name.c_str());
            return;
        }

        // Loading compiles: a script with a syntax error is reported at load time,
        // which is where the rest of the asset's problems are reported.
        if (!RefreshDeclarations()) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "[script] asset %s failed to compile", m_name.c_str());
        }
    }
} // namespace Engine

#include "__generated__/ScriptAsset.h.inc"
