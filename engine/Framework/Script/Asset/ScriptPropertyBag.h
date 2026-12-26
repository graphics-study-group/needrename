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
    /** @brief Scene overrides for the declared properties of one script instance. */
    class FRAMEWORK_API REFL_SER_CLASS(REFL_WHITELIST) ScriptPropertyBag final {
        REFL_SER_BODY_FINAL(ScriptPropertyBag)
    public:
        REFL_ENABLE ScriptPropertyBag() = default;

        ~ScriptPropertyBag() = default;

        /**
         * @brief Store an override.
         *
         * @param name Property name.
         * @param value Scene value.
         */
        void Set(const std::string &name, ScriptPropertyValue value);

        /**
         * @brief Restore the class default for the next instantiation.
         *
         * @param name Property name.
         */
        void Remove(const std::string &name);

        /**
         * @brief Check for a scene override.
         *
         * @param name Property name.
         * @return True if a value is stored.
         */
        bool Has(const std::string &name) const noexcept;

        /**
         * @brief Look up a scene override.
         *
         * @param name Property name.
         * @return The stored value or nullptr.
         */
        const ScriptPropertyValue *Find(const std::string &name) const noexcept;

        /** @brief Get scene overrides ordered by property name. */
        const std::map<std::string, ScriptPropertyValue> &GetValues() const noexcept;

        /** @brief Reset all scene overrides. */
        void Clear() noexcept;

        /**
         * @brief Write the scene overrides.
         *
         * @param archive Destination archive.
         */
        void save_to_archive(AnnoRefl::Archive &archive) const;

        /**
         * @brief Read the scene overrides.
         *
         * @param archive Source archive.
         */
        void load_from_archive(AnnoRefl::Archive &archive);

    private:
        std::map<std::string, ScriptPropertyValue> m_values{};
    };
} // namespace Engine

#endif // SCRIPT_ASSET_SCRIPTPROPERTYBAG_INCLUDED
