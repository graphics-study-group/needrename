#ifndef FRAMEWORK_SCRIPTSYSTEM_INCLUDED
#define FRAMEWORK_SCRIPTSYSTEM_INCLUDED

#include "Component/ScriptPropertyValue.h"
#include "Framework/framework_export.h"
#include <Script/ScriptVM.h>
#include <Script/Value/ScriptReference.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <Script/Binding/ScriptCallContext.h>

namespace AnnoRefl {
    class Type;
    class Var;
} // namespace AnnoRefl

namespace Engine {
    class SystemManager;
    class ScriptAsset;
    class ScriptComponent;
    class ScriptPropertyBag;

    enum class ScriptEnvironmentKind {
        Game,
        Pipeline,
        Inspection
    };

    /** @brief Connects scene components, assets and render pipelines to a ScriptVM. */
    class FRAMEWORK_API ScriptEnvironment {
    public:
        /**
         * @brief Install Framework bindings and seal the VM.
         *
         * @param kind Select the host services available to this VM.
         * @param cache Optional shared compiled chunks.
         * @param systems Registry shared by the host and its scenes.
         */
        ScriptEnvironment(
            SystemManager &systems, ScriptEnvironmentKind kind, std::shared_ptr<ScriptBytecodeCache> cache = {}
        );

        /**
         * @brief Track the lifetime of these bindings.
         *
         * @return A token that expires on teardown.
         */
        std::weak_ptr<void> Lifetime() const noexcept {
            return m_lifetime;
        }

        /**
         * @brief Find the Framework bindings for a VM.
         *
         * @param state Calling Luau state.
         * @return The active bindings or nullptr.
         */
        static ScriptEnvironment *FromState(ScriptCallContext *state) noexcept;

        /**
         * @brief Cache property declarations on first use in this VM.
         *
         * @param asset Script defining the properties.
         * @return Declarations for the asset GUID.
         */
        const std::vector<ScriptPropertyDeclaration> &Properties(const ScriptAsset &asset);
        /** @brief Release module and instance references. */
        ~ScriptEnvironment();
        ScriptEnvironment(const ScriptEnvironment &) = delete;
        ScriptEnvironment &operator=(const ScriptEnvironment &) = delete;

        /** @brief Borrow the host VM. */
        ScriptCallContext *Context() const noexcept;

        /**
         * @brief Create a component instance with scene overrides applied to class defaults.
         *
         * @param asset Script class to instantiate.
         * @param component Owner of the instance and its property overrides.
         * @return The instance handle or an empty reference on failure.
         */
        ScriptInstance Instantiate(ScriptAsset &asset, ScriptComponent &component);

        /**
         * @brief Run OnStop and release the instance.
         *
         * @param instance Handle returned by Instantiate.
         */
        void DestroyInstance(ScriptInstance instance, bool started = true);

        /**
         * @brief Invoke an optional lifecycle callback.
         *
         * @param instance Target instance.
         * @param callback_name Lifecycle method name.
         * @return True on success or when the callback is absent.
         */
        bool CallCallback(ScriptInstance instance, const char *callback_name);

        /** @brief Copy a live Inspector value without changing the persisted override. */
        bool ReadProperty(
            ScriptInstance instance, const ScriptPropertyDeclaration &property, ScriptPropertyValue &value
        );

        /**
         * @brief Update a live instance field.
         *
         * @param instance Target instance.
         * @param name Property name.
         * @param value Value to assign.
         * @return True if the field was updated.
         */
        bool PushProperty(ScriptInstance instance, const std::string &name, const ScriptPropertyValue &value);

        /**
         * @brief Read the script class Properties table.
         *
         * @param asset Script defining the class.
         * @param out Receives the declared names, kinds and defaults.
         * @return True if the class table loaded successfully.
         */
        bool ReadPropertyDeclarations(const ScriptAsset &asset, std::vector<ScriptPropertyDeclaration> &out);

        /**
         * @brief Push the script class table onto the VM stack.
         *
         * @param asset Script to load in this VM.
         * @return True if the table was pushed. Failure preserves the stack.
         */
        bool PushAssetClass(ScriptAsset &asset);

        /** @brief Invoke an explicitly exposed method on a running component. */
        bool CallPublic(
            const ScriptComponent &component, const std::string &method, const std::vector<ScriptValue> &args
        );

        /** @brief Count proxy reads, writes and calls since the last reset. */
        uint64_t GetProxyCrossingCount() const noexcept;
        /** @brief Count a proxy access. */
        void IncrementProxyCrossingCount() noexcept;
        /** @brief Start a new proxy measurement. */
        void ResetProxyCrossingCount() noexcept;

        /**
         * @brief Log a script diagnostic.
         *
         * @param message Diagnostic text.
         */
        void ReportError(const std::string &message) const;

    private:
        ScriptVM m_vm;
        SystemManager &m_systems;
        std::shared_ptr<void> m_lifetime = std::make_shared<int>();
        struct impl;
        std::unique_ptr<impl> pimpl;
    };

    class Scene;

    /** @brief Own the independent environments of a Framework host.
     *
     * Play resets only the game session. Graph callbacks remain bound to their
     * originating pipeline state until the renderer retires them.
     */
    class FRAMEWORK_API ScriptSystem {
    public:
        explicit ScriptSystem(SystemManager &systems) : m_systems(systems) {
        }
        ScriptEnvironment &Game();
        ScriptEnvironment &Pipeline();
        ScriptEnvironment &Inspection();
        ScriptEnvironment *ActiveGame();
        /** @brief Prepare all attached scripts. Each scene still owns its Init queue. */
        void BeginPlay();
        /** @brief Stop all scenes before the shared game VM is retired. */
        void EndPlay();
        bool IsPlaying() const noexcept {
            return m_playing;
        }

    private:
        SystemManager &m_systems;
        std::shared_ptr<ScriptBytecodeCache> m_cache = std::make_shared<ScriptBytecodeCache>();
        friend class ScriptComponent;
        std::vector<ComponentHandle> m_components;
        bool m_playing{true};
        std::unique_ptr<ScriptEnvironment> m_game;
        std::unique_ptr<ScriptEnvironment> m_pipeline;
        std::unique_ptr<ScriptEnvironment> m_editor;
    };
} // namespace Engine

#endif // FRAMEWORK_SCRIPTSYSTEM_INCLUDED
