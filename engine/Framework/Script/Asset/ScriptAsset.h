#ifndef SCRIPT_ASSET_SCRIPTASSET_INCLUDED
#define SCRIPT_ASSET_SCRIPTASSET_INCLUDED

#include "Framework/framework_export.h"

#include <AnnoRefl/macros.h>
#include <Asset/Asset.h>

#include <string>

namespace AnnoRefl {
    class Archive;
}

namespace Engine {
    /** @brief Project script asset with Luau source in a sibling source file. */
    class FRAMEWORK_API REFL_SER_CLASS(REFL_WHITELIST) ScriptAsset : public Asset {
        REFL_SER_BODY_OVERRIDE(ScriptAsset)
    public:
        REFL_ENABLE ScriptAsset() = default;

        virtual ~ScriptAsset() = default;

        /** @brief Asset display name. */
        REFL_SER_ENABLE std::string m_name{};
        /** @brief Class name for instance lookup. */
        REFL_SER_ENABLE std::string m_class_name{};

        /**
         * @brief Set the asset source.
         *
         * @param source Luau module text.
         */
        void SetSource(std::string source);

        /** @brief Read the Luau source stored with the asset. */
        const std::string &GetSource() const noexcept;

        /**
         * @brief Save the asset and its source sidecar.
         *
         * @param archive Destination archive.
         */
        virtual void save_asset_to_archive(AnnoRefl::Archive &archive) const override;

        /**
         * @brief Load the asset and validate its source.
         *
         * @param archive Source archive.
         */
        virtual void load_asset_from_archive(AnnoRefl::Archive &archive) override;

    private:
        std::string m_source{};
    };
} // namespace Engine

#endif // SCRIPT_ASSET_SCRIPTASSET_INCLUDED
