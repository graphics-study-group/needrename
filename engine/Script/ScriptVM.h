#pragma once
#include "Value/ScriptValue.h"
#include "script_export.h"
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "Binding/ScriptCallContext.h"
namespace AnnoRefl {
    class Type;
}
namespace Engine {
    struct ScriptModuleID {
        std::string key;
    };

    struct ScriptError {
        enum class Code {
            None,
            Compile,
            Cycle,
            Execute,
            InvalidExport,
            InvalidTarget
        };
        Code code{};
        std::string source;
        std::string message;
        std::string traceback;
    };

    /** @brief Shared by one serial host. Compiler options and version are fixed for its lifetime. */
    struct ScriptBytecodeCache {
        std::unordered_map<std::string, std::string> chunks;
    };

    /**
     * @brief Owns an isolated Luau VM and its module cache on one host thread.
     *
     * Configure bindings and modules before Seal or the first Load.
     */
    class SCRIPT_API ScriptVM {
    public:
        using Value = ScriptValue;
        using Arguments = std::vector<Value>;
        using Function = std::function<Value(const Arguments &)>;
        using Resolver = std::function<std::string(const std::string &)>;
        /** @brief Open the safe standard libraries in a fresh VM. */
        explicit ScriptVM(std::shared_ptr<ScriptBytecodeCache> cache = {});
        /** @brief Release all remaining references and close the VM. */
        ~ScriptVM();
        ScriptVM(const ScriptVM &) = delete;
        ScriptVM &operator=(const ScriptVM &) = delete;

        /**
         * @brief Register a global function.
         *
         * @param name Global function name.
         * @param function Host callback.
         */
        void Bind(std::string name, Function function);

        /**
         * @brief Bind a reflected object.
         *
         * @param name Global object name.
         * @param type Reflected type.
         * @param resolve Resolves each access to a live address or nullptr.
         */
        void BindObject(
            const std::string &name, std::shared_ptr<const AnnoRefl::Type> type, std::function<void *()> resolve
        );

        /**
         * @brief Provide a module for require.
         *
         * @param name Module name.
         * @param source Luau module source.
         */
        void Preload(std::string name, std::string source);

        /**
         * @brief Set the module resolver.
         *
         * @param resolver Supplies source for unresolved module names.
         */
        void SetResolver(Resolver resolver);

        /**
         * @brief Compile a chunk onto the VM stack.
         *
         * @param name Source name for diagnostics.
         * @param source Luau code.
         * @return True if the function was pushed. Failure preserves the stack.
         */
        bool PushChunk(const std::string &name, const std::string &source);

        /**
         * @brief Seal the VM and load a module by name.
         *
         * @param name Cache key in this VM.
         * @param source Luau source used on a cache miss.
         * @return A module handle or an empty reference on failure.
         */
        ScriptModule Load(const std::string &name, const std::string &source);

        /**
         * @brief Create an instance that inherits the module methods.
         *
         * @param module Module handle in this VM.
         * @return An instance handle, or an empty reference on failure.
         */
        ScriptInstance Instantiate(const ScriptModule &module);
        /** @brief Execute a canonical module on the caller's stack, retaining exports on the VM root. */
        ScriptModule LoadModule(
            const ScriptModuleID &id,
            const std::string &chunk,
            const std::string &source,
            ScriptError &error,
            ScriptCallContext *caller = nullptr
        );
        ScriptModule FindModule(const ScriptModuleID &id) const;
        bool PushValue(const ScriptValue &value);

        /**
         * @brief Call a module function or instance method.
         *
         * @param target Module or instance handle.
         * @param method Function name.
         * @param args Arguments following the implicit self for instance calls.
         * @param result Receives the return value on success.
         * @return True on success. LastError reports failures.
         */
        bool Call(
            const std::variant<ScriptModule, ScriptInstance> &target,
            const std::string &method,
            const Arguments &args,
            Value &result
        );

        /** @brief Get the latest load or call diagnostic. */
        const std::string &LastError() const;
        /** @brief Freeze host globals and standard libraries. */
        void Seal();

        /** @brief Borrow the VM for host bindings. */
        ScriptCallContext *Context() const noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };

    /**
     * @brief Check Luau source in an isolated compiler state.
     *
     * @param source Luau code.
     * @param chunk_name Source name for diagnostics.
     * @param error Receives the diagnostic on failure.
     * @return True if the chunk compiles and loads.
     */
    SCRIPT_API bool CompileScriptSource(const std::string &source, const std::string &chunk_name, std::string &error);
} // namespace Engine
