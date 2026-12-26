#include "ScriptAsset.h"

#include "Script/ScriptSystem.h"

#include <AnnoRefl/serialization.h>
#include <SDL3/SDL.h>

#include <cstring>

namespace Engine {
    namespace {
        constexpr const char *SOURCE_EXTRA_DATA_KEY = "source_extra_data_id";
        constexpr const char *SOURCE_SIDECAR_EXTENSION = ".luau";
    } // namespace

    /** @brief Set the asset's Luau source. */
    void ScriptAsset::SetSource(std::string source) {
        m_source = std::move(source);
    }

    /** @brief Return the asset's Luau source. */
    const std::string &ScriptAsset::GetSource() const noexcept {
        return m_source;
    }

    /** @brief Save script metadata and its companion source file. */
    void ScriptAsset::save_asset_to_archive(AnnoRefl::Archive &archive) const {
        auto &json = *archive.m_cursor;
        const size_t source_extra_data_id = archive.create_new_extra_data_buffer(SOURCE_SIDECAR_EXTENSION);
        archive.m_context->json["%extra_data"][source_extra_data_id]["%named"] = true;
        json[SOURCE_EXTRA_DATA_KEY] = source_extra_data_id;

        auto &data = archive.m_context->extra_data[source_extra_data_id];
        data.assign(
            reinterpret_cast<const std::byte *>(m_source.data()),
            reinterpret_cast<const std::byte *>(m_source.data()) + m_source.size()
        );

        Asset::save_asset_to_archive(archive);
    }

    /** @brief Restore the source and validate it before use. */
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

        std::string error;
        if (!CompileScriptSource(m_source, m_name, error)) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "[script] %s", error.c_str());
        }
    }
} // namespace Engine

#include "__generated__/ScriptAsset.h.inc"
