#pragma once
#include "script_export.h"
#include <functional>
#include <memory>
#include <string>
#include <variant>
#include <vector>

struct lua_State;
namespace AnnoRefl {
    class Type;
}
namespace Engine {
    /** @brief Isolated Luau execution environment for one host thread. */
    class SCRIPT_API ScriptSystem {
    public:
        using Value = std::variant<std::monostate, double, bool, std::string>;
        using Arguments = std::vector<Value>;
        using Function = std::function<Value(const Arguments &)>;
        using Resolver = std::function<std::string(const std::string &)>;
        /** @brief Open the safe standard libraries in a fresh VM. */
        ScriptSystem();
        /** @brief Release all remaining references and close the VM. */
        ~ScriptSystem();
        /** @brief A VM cannot be copied. */
        ScriptSystem(const ScriptSystem &) = delete;
        /** @brief Preserve ownership of this VM. */
        ScriptSystem &operator=(const ScriptSystem &) = delete;
        /** @brief Bind a native function before the first load. */
        void Bind(std::string name, Function function);
        /**
         * @brief Bind an object through a resolver invoked on every proxy access.
         *
         * @param name Global name visible to scripts.
         * @param type Registered public type.
         * @param resolve Return the live address, or nullptr after retirement.
         */
        void BindObject(
            const std::string &name, std::shared_ptr<const AnnoRefl::Type> type, std::function<void *()> resolve
        );
        /** @brief Provide source for a named require target. */
        void Preload(std::string name, std::string source);
        /** @brief Resolve unknown module names to source. */
        void SetResolver(Resolver resolver);
        /**
         * @brief Compile a host chunk and push its function on the VM stack.
         *
         * @param name Source name for diagnostics.
         * @param source Luau source text.
         * @return False on failure, with the stack unchanged.
         */
        bool PushChunk(const std::string &name, const std::string &source);
        /** @brief Compile and cache a table module. Return zero on failure. */
        int Load(const std::string &name, const std::string &source);
        /** @brief Create a private receiver inheriting the module's methods. */
        int Instantiate(int module);
        /** @brief Invoke a function, supplying self for an instance. */
        bool Call(int target, const std::string &method, const Arguments &args, Value &result);
        /** @brief Release an instance without invoking host callbacks. */
        void Release(int instance);
        /** @brief Return the last compilation or invocation diagnostic. */
        const std::string &LastError() const;
        /** @brief Freeze host globals and standard libraries. */
        void Seal();
        /** @brief Borrow the VM for low-level host bindings. */
        lua_State *GetState() const noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
    /** @brief Check source syntax without a live host. */
    SCRIPT_API bool CompileScriptSource(const std::string &source, const std::string &chunk_name, std::string &error);
} // namespace Engine
