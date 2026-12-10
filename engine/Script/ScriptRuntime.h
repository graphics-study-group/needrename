#ifndef SCRIPT_SCRIPTRUNTIME_INCLUDED
#define SCRIPT_SCRIPTRUNTIME_INCLUDED

#include "ScriptValue.h"
#include "script_export.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct lua_State;

namespace AnnoRefl {
    class Type;
    class Var;
} // namespace AnnoRefl

namespace Engine {
    class ScriptAsset;
    class ScriptComponent;
    class ScriptPropertyBag;

    /// @brief A live script instance: the VM registry reference to its table.
    using ScriptInstanceHandle = int32_t;

    /// @brief The value of an invalid instance handle.
    constexpr ScriptInstanceHandle k_invalid_script_instance = 0;

    /**
     * @brief The engine's single Luau VM, and every script instance that lives in it.
     *
     * One VM per engine instance. It is created *after* reflection type registration
     * (so the proxy sees the whole registry) and before any scene loads, and it is
     * destroyed after the world and its scenes, so a component destructor's stop
     * callback still sees a live VM.
     *
     * The runtime owns the VM's safe stdlib subset, the reflection proxy's metatable
     * cache, the `engine://` preloaded modules, the per-VM require cache, and error
     * reporting. Nothing here is per-frame: lifecycle calls arrive through the
     * existing component virtuals.
     */
    class SCRIPT_API ScriptRuntime {
    public:
        /// @brief Create the VM. Call after the engine's type registration, before loading a scene.
        static void Initialize();
        /// @brief Destroy the VM. Call after the world and its scenes are destroyed.
        static void Shutdown();
        static bool IsInitialized() noexcept;
        /// @brief Get the runtime. Throws when it was not initialized.
        static ScriptRuntime &GetInstance();
        /// @brief Get the runtime, or nullptr when it was not initialized.
        static ScriptRuntime *TryGetInstance() noexcept;

        ScriptRuntime();
        ~ScriptRuntime();
        ScriptRuntime(const ScriptRuntime &) = delete;
        ScriptRuntime &operator=(const ScriptRuntime &) = delete;

        lua_State *GetState() const noexcept;

        /**
         * @brief Compile a chunk and return a registry reference to its function.
         *
         * @param source The Luau source.
         * @param chunk_name The name errors and traces show for the chunk.
         * @return A registry reference, or 0 when compilation failed (the error is
         *         reported through the log sink).
         */
        int CompileChunk(const std::string &source, const std::string &chunk_name);

        /// @brief Release a registry reference obtained from this runtime.
        void ReleaseReference(int reference) noexcept;

        /**
         * @brief Create a script instance for a component.
         *
         * Compiles the asset's source once per VM, creates the instance table with
         * the merged property values, and wires the engine-side handles the script
         * base class exposes. The instance is not started here: the component's
         * deferred initialization calls the start callback.
         *
         * @return The instance handle, or k_invalid_script_instance on failure.
         */
        ScriptInstanceHandle Instantiate(ScriptAsset &asset, ScriptComponent &component);

        /// @brief Run the instance's stop callback and release it.
        void DestroyInstance(ScriptInstanceHandle instance);

        /// @brief Call a lifecycle callback if the instance defines it.
        /// @return False when the call failed; the error has been reported.
        bool CallCallback(ScriptInstanceHandle instance, const char *callback_name);

        /// @brief Push one declared property value into a live instance.
        /// @return False when the assignment failed; the error has been reported.
        bool PushProperty(ScriptInstanceHandle instance, const std::string &name, const ScriptPropertyValue &value);

        /// @brief The script class name an instance reports.
        const std::string &GetInstanceClassName(ScriptInstanceHandle instance) const;

        /**
         * @brief Read a script class's declared properties out of its module table.
         *
         * Executes the asset's chunk in the VM (compiling it on first use) and reads
         * the `Properties` table its class returns. Called when the asset loads, so
         * the declarations and defaults exist before any component instantiates it.
         *
         * @return False when the source does not compile; the error has been logged.
         */
        bool ReadPropertyDeclarations(ScriptAsset &asset, std::vector<ScriptPropertyDeclaration> &out);

        /**
         * @brief Push an asset's class table onto the VM stack.
         *
         * Compiles and executes the asset once per VM, the same way component
         * instantiation does. Exposed for host code that drives a script outside a
         * component (the pipeline-script kind), which needs the class table to call
         * one of its functions.
         *
         * @return False with nothing pushed when the source does not compile or does
         *         not return a table.
         */
        bool PushAssetClass(ScriptAsset &asset);

        /**
         * @brief Invoke a method on every live instance of a script class.
         *
         * Instances are found by scanning the main scene's components (the
         * established system-scans-components pattern); there is no name registry to
         * keep in sync with component lifetimes.
         *
         * @param class_name The script class name (the asset's class name).
         * @param method The method name inside the instance table.
         * @param args Argument values; numbers, strings, booleans and vectors cross.
         * @return How many instances received the call.
         */
        uint32_t InvokeByClassName(
            const std::string &class_name, const std::string &method, const std::vector<ScriptValue> &args
        );

        /**
         * @brief The number of proxy crossings (member reads/writes and calls) the
         * runtime has performed.
         *
         * The benchmark in the change's tests reads it to report the cost of the
         * bridge itself, separately from the frame cost of driving components.
         */
        uint64_t GetProxyCrossingCount() const noexcept;
        void IncrementProxyCrossingCount() noexcept;
        void ResetProxyCrossingCount() noexcept;

        /// @brief Report a script error with its chunk name and location.
        void ReportError(const std::string &message) const;

    private:
        struct impl;
        std::unique_ptr<impl> pimpl;
    };

    /**
     * @brief Compile a Luau chunk without an engine runtime, for tools and tests.
     *
     * Used by the runtime and by the property-declaration reader; it validates a
     * source through the same compiler settings the VM uses.
     *
     * @return True when the source compiles; `error` carries the message otherwise.
     */
    SCRIPT_API bool CompileScriptSource(const std::string &source, const std::string &chunk_name, std::string &error);
} // namespace Engine

#endif // SCRIPT_SCRIPTRUNTIME_INCLUDED
