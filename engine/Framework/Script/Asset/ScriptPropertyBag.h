#ifndef SCRIPT_ASSET_SCRIPTPROPERTYBAG_INCLUDED
#define SCRIPT_ASSET_SCRIPTPROPERTYBAG_INCLUDED

#include "Framework/Script/ScriptValue.h"
#include "Framework/framework_export.h"

#include <AnnoRefl/macros.h>

#include <map>
#include <string>

namespace AnnoRefl {
    class Archive;
}

namespace Engine {
    /**
     * @brief The per-instance script property values a scene stores.
     *
     * A reflected value type with custom archive methods, like `AssetRef`: it
     * serializes as JSON under the standard component-field key, and it is pure data,
     * which is what lets it survive the scene asset's documented double
     * deserialization. Names are ordered so a saved scene stays stable.
     *
     * The declared property metadata (name, kind, default) lives on the script class;
     * this bag only holds what a scene overrides.
     */
    class FRAMEWORK_API REFL_SER_CLASS(REFL_WHITELIST) ScriptPropertyBag final {
        REFL_SER_BODY_FINAL(ScriptPropertyBag)
    public:
        REFL_ENABLE ScriptPropertyBag() = default;
        ~ScriptPropertyBag() = default;

        /// @brief Store a value, replacing any previous one for that name.
        void Set(const std::string &name, ScriptPropertyValue value);

        /// @brief Remove a value; a script that declares it falls back to its default.
        void Remove(const std::string &name);

        bool Has(const std::string &name) const noexcept;
        const ScriptPropertyValue *Find(const std::string &name) const noexcept;

        /// @brief Everything stored, ordered by property name.
        const std::map<std::string, ScriptPropertyValue> &GetValues() const noexcept;

        void Clear() noexcept;

        /// @brief Serialize as JSON under the archive cursor.
        void save_to_archive(AnnoRefl::Archive &archive) const;
        /// @brief Deserialize from JSON under the archive cursor.
        void load_from_archive(AnnoRefl::Archive &archive);

    private:
        std::map<std::string, ScriptPropertyValue> m_values{};
    };
} // namespace Engine

#endif // SCRIPT_ASSET_SCRIPTPROPERTYBAG_INCLUDED
