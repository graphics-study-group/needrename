#ifndef SCRIPT_COMPONENT_SCRIPTCOMPONENT_INCLUDED
#define SCRIPT_COMPONENT_SCRIPTCOMPONENT_INCLUDED

#include "Framework/Script/Asset/ScriptPropertyBag.h"
#include "Framework/Script/ScriptRuntime.h"
#include "Framework/framework_export.h"
#include "Script/Asset/ScriptAsset.h"

#include <AnnoRefl/macros.h>
#include <Asset/AssetRef.h>
#include <Framework/Component/Component.h>

#include <string>

namespace Engine {
    /**
     * @brief A component that runs a script asset.
     *
     * It rides the existing component machinery with no new loop, hook, or per-frame
     * system call: activation acquires the asset and instantiates the script, the
     * deferred initialization (which runs once the siblings are ready) maps to the
     * script's start callback, the per-frame tick maps to its update callback, and
     * destruction maps to its stop callback.
     */
    class FRAMEWORK_API REFL_SER_CLASS(REFL_WHITELIST) ScriptComponent : public Component {
        REFL_SER_BODY_OVERRIDE(ScriptComponent)
    public:
        REFL_ENABLE explicit ScriptComponent(const GameObject &parent);
        virtual ~ScriptComponent() override;

        void Awake() override;
        void Init() override;
        void Tick() override;

        /// @brief The script asset this component runs.
        REFL_SER_ENABLE AssetRef m_script_asset{};
        /// @brief The per-instance property values the scene stores.
        REFL_SER_ENABLE ScriptPropertyBag m_properties{};

        /// @brief Whether the script instance exists and is receiving updates.
        bool IsRunning() const noexcept;

        /// @brief The class name the running script (or its asset) reports.
        const std::string &GetScriptClassName() const noexcept;

        /// @brief The instance handle the runtime knows this component by.
        ScriptInstanceHandle GetInstanceHandle() const noexcept;

        /**
         * @brief Push one declared property into the live instance.
         *
         * The inspector's edit path: stores the value in the bag and, when an
         * instance is live, hands it to the script immediately, so a tuned value
         * takes effect on the next update without a reload. Persistence still
         * happens through the normal scene-save flow.
         *
         * @return False when the value does not fit the declared property; the
         *         engine-side state is then unchanged.
         */
        bool SetProperty(const std::string &name, const ScriptPropertyValue &value);

        /// @brief The declared properties of the component's script asset.
        const std::vector<ScriptPropertyDeclaration> &GetDeclaredProperties() const noexcept;

        /// @brief Whether an error has disabled this instance until the scene reloads.
        bool IsDisabledByError() const noexcept;

    private:
        /// @brief Acquire the asset, instantiate, and merge the stored property values.
        void Instantiate();

        ScriptInstanceHandle m_instance{k_invalid_script_instance};
        std::string m_class_name{};
        bool m_started{false};
        bool m_failed{false};
    };
} // namespace Engine

#endif // SCRIPT_COMPONENT_SCRIPTCOMPONENT_INCLUDED
