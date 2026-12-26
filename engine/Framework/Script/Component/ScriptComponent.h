#ifndef SCRIPT_COMPONENT_SCRIPTCOMPONENT_INCLUDED
#define SCRIPT_COMPONENT_SCRIPTCOMPONENT_INCLUDED

#include "Framework/Script/Asset/ScriptAsset.h"
#include "Framework/Script/ScriptSystem.h"
#include "Framework/framework_export.h"
#include "ScriptPropertyBag.h"

#include <AnnoRefl/macros.h>
#include <Asset/AssetRef.h>
#include <Framework/Component/Component.h>

#include <string>

namespace Engine {
    /** @brief Drives a Luau instance through the component lifecycle. */
    class FRAMEWORK_API REFL_SER_CLASS(REFL_WHITELIST) ScriptComponent : public Component {
        REFL_SER_BODY_OVERRIDE(ScriptComponent)
    public:
        /**
         * @brief Attach script behaviour to a game object.
         *
         * @param parent Owning game object.
         */
        REFL_ENABLE explicit ScriptComponent(const GameObject &parent);
        /** @brief Run OnStop and release the instance. */
        virtual ~ScriptComponent() override;

        /** @brief Instantiate the script with the scene property overrides. */
        void Awake() override;
        void OnDestroy() override;

        /** @brief Read the current session field or the configured edit-time value. */
        ScriptPropertyValue DisplayedValue(const ScriptPropertyDeclaration &property) const;
        /** @brief Restore the authored value in play or remove the override in edit mode. */
        void ResetProperty(const ScriptPropertyDeclaration &property);
        /** @brief Run OnStart after component activation. */
        void Init() override;
        /** @brief Run OnUpdate for an active instance. */
        void Tick() override;

        /** @brief Script class for this component. */
        REFL_SER_ENABLE AssetRef m_script_asset{};
        /** @brief Property overrides stored in the scene. */
        REFL_SER_ENABLE ScriptPropertyBag m_properties{};

        /** @brief Check whether a live instance is eligible for updates. */
        bool IsRunning() const noexcept;

        /**
         * @brief Display the assigned asset name.
         *
         * @return The script class name, defaulting to the asset name.
         */
        const std::string &GetScriptClassName() const noexcept;

        /**
         * @brief Identify this instance in the runtime.
         *
         * @return The instance handle or ScriptInstance{}.
         */
        ScriptInstance GetInstanceHandle() const noexcept;

        /**
         * @brief Edit a live property or store an edit-time override.
         *
         * Play mode never changes serialized values.
         * @param name Declared property name.
         * @param value Value matching the declared kind.
         * @return True if the edit and any live update succeeded.
         */
        bool SetProperty(const std::string &name, const ScriptPropertyValue &value);

        /** @brief Get the class property declarations and defaults. */
        const std::vector<ScriptPropertyDeclaration> &GetDeclaredProperties() const noexcept;

        /** @brief Check whether a script error disabled this instance. */
        bool IsDisabledByError() const noexcept;

    private:
        void Instantiate();
        friend class ScriptSystem;
        void PrepareInstance();
        void StopInstance();

        ScriptInstance m_instance{};
        std::string m_class_name{};
        bool m_started{false};
        bool m_running{false};
        bool m_failed{false};
    };
} // namespace Engine

#endif // SCRIPT_COMPONENT_SCRIPTCOMPONENT_INCLUDED
