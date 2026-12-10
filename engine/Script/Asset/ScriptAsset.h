#ifndef SCRIPT_ASSET_SCRIPTASSET_INCLUDED
#define SCRIPT_ASSET_SCRIPTASSET_INCLUDED

#include "Script/ScriptValue.h"
#include "Script/script_export.h"

#include <AnnoRefl/macros.h>
#include <Asset/Asset.h>

#include <string>
#include <vector>

namespace AnnoRefl {
    class Archive;
}

namespace Engine {
    /**
     * @brief A script the project owns: Luau source in a numbered sidecar.
     *
     * Shaped like `ShaderAsset`: the human-authored source travels as extra data
     * next to the archive, so it stays readable and diffable, and loading compiles it
     * through the VM. v1 is source-only — there is no store-mode or bytecode field,
     * so a later bytecode mode can be added without touching what is on disk today.
     *
     * The `%type` name (`Engine::ScriptAsset`) is final from day one: scenes
     * reference it from the moment this lands.
     */
    class SCRIPT_API REFL_SER_CLASS(REFL_WHITELIST) ScriptAsset : public Asset {
        REFL_SER_BODY_OVERRIDE(ScriptAsset)
    public:
        REFL_ENABLE ScriptAsset() = default;
        virtual ~ScriptAsset() = default;

        /// @brief Display name, usually the file stem.
        REFL_SER_ENABLE std::string m_name{};
        /// @brief The script class name instances report and `Invoke` looks up.
        REFL_SER_ENABLE std::string m_class_name{};

        /// @brief Replace the source (the importer's entry point).
        void SetSource(std::string source);

        /// @brief The Luau source, as authored.
        const std::string &GetSource() const noexcept;

        /// @brief The properties the script class declares, with their defaults.
        const std::vector<ScriptPropertyDeclaration> &GetDeclaredProperties() const noexcept;

        /**
         * @brief Compile the source and read the declared properties out of its class.
         *
         * Called by the loader, so a broken script is reported when the asset loads
         * rather than when a component first ticks. A runtime that is not
         * initialized leaves the declarations empty and defers the check.
         *
         * @return False when the source did not compile; the error has been logged.
         */
        bool RefreshDeclarations();

        virtual void save_asset_to_archive(AnnoRefl::Archive &archive) const override;
        virtual void load_asset_from_archive(AnnoRefl::Archive &archive) override;

    private:
        std::string m_source{};
        std::vector<ScriptPropertyDeclaration> m_declared_properties{};
    };
} // namespace Engine

#endif // SCRIPT_ASSET_SCRIPTASSET_INCLUDED
