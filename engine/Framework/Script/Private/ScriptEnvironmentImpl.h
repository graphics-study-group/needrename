#pragma once
#include <Framework/Script/ScriptBridge.h>
#include <Framework/Script/ScriptSystem.h>
#include <Script/Binding/ScriptBindingRegistry.h>

namespace Engine {
    namespace detail {
        void ReportScriptError(const std::string &message);
    }
    /** @brief Connect framework assets and component instances to a shared script VM. */
    struct ScriptEnvironment::impl {
        ScriptBindingRegistry bindings;
        ScriptBridge::ProxyHooks hooks{};
        ScriptVM &system;
        ScriptCallContext *state;

        /** @brief Attach the runtime to its host script system. */
        explicit impl(ScriptVM &scripts) : system(scripts), state(scripts.Context()) {
        }

        std::weak_ptr<void> lifetime;
        std::unordered_map<std::string, ScriptModule> engine_module_refs{};

        // Tokens are compared by VM identity. A string never grants access to a reflected class.
        std::unordered_map<std::string, ScriptTable> component_tokens;
        std::unordered_map<GUID, std::vector<ScriptPropertyDeclaration>> properties;
        uint64_t proxy_crossings{0};

        bool Call(int argument_count, int result_count, const char *what);
        bool PushEngineModule(const std::string &name, ScriptCallContext *caller = nullptr);
        bool PushAssetModule(const ScriptAsset &asset, bool require_table = true, ScriptCallContext *caller = nullptr);
        bool Require(ScriptCallContext *caller, const std::string &requirer, const std::string &path);
        void RegisterFacade(bool gameplay);
        void RegisterEngineModules();
        void InstallRequire();
    };

} // namespace Engine
