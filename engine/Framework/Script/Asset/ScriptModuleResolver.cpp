#include "EmbeddedModules.h"
#include "ScriptAsset.h"
#include <Asset/AssetDatabase/AssetDatabase.h>
#include <Asset/AssetDatabase/AssetPath.h>
#include <Asset/AssetManager/AssetManager.h>
#include <Asset/AssetRuntime.h>
#include <Framework/Script/Private/ScriptEnvironmentImpl.h>
#include <filesystem>

namespace Engine {
    using detail::ReportScriptError;
    namespace {
        /** @brief Normalize relative imports without letting them escape the mounted root. */
        std::string ResolveRequirePath(std::string requirer, const std::string &path) {
            if (requirer.starts_with('@')) requirer.erase(0, 1);
            const bool absolute = path.find("://") != std::string::npos;
            const auto &source = absolute ? path : requirer;
            const auto split = source.find("://");
            const auto scheme = split == std::string::npos ? "res" : source.substr(0, split);
            if (scheme != "res" && scheme != "builtin") return {};
            auto local = std::filesystem::path(source.substr(split == std::string::npos ? 0 : split + 3));
            if (!absolute) local = local.parent_path() / path;
            local = local.lexically_normal();
            if (local.has_root_path() || local.empty() || *local.begin() == "..") return {};
            if (local.extension() == ".luau") local.replace_extension();
            return scheme + "://" + local.generic_string();
        }
    } // namespace

    /** @brief Push a built-in engine module. */
    bool ScriptEnvironment::impl::PushEngineModule(const std::string &name, ScriptCallContext *caller) {
        if (!caller) caller = state;
        const auto it = engine_module_refs.find(name);
        if (it == engine_module_refs.end()) {
            return false;
        }
        it->second.Push(*caller);
        return caller->IsTable(-1);
    }

    /** @brief Load an asset class once per VM and push its cached table. */
    bool ScriptEnvironment::impl::PushAssetModule(
        const ScriptAsset &asset, bool require_table, ScriptCallContext *caller
    ) {
        if (!caller) caller = state;
        const GUID guid = asset.GetGUID();
        const ScriptModuleID id{guid.string()};
        if (auto cached = system.FindModule(id)) {
            cached.Push(*caller);
            if (!require_table || caller->IsTable(-1)) return true;
            caller->Pop(1);
            return false;
        }

        // Relative imports resolve from the project path in the chunk name.
        std::string chunk_name = "@" + asset.m_name + ".luau";
        auto &asset_runtime = GetAssetRuntime();
        if (asset_runtime.asset_database != nullptr) {
            try {
                const AssetPath path = asset_runtime.asset_database->GetAssetPath(guid);
                if (!path.IsEmpty()) {
                    std::filesystem::path as_path = path.GetSubPath();
                    as_path.replace_extension(".luau");
                    chunk_name = "@" + std::string(path.GetScheme()) + "://" + as_path.generic_string();
                }
            } catch (const std::runtime_error &) {
                // Use the asset name for scripts pending registration.
            }
        }

        ScriptError error;
        if (!system.LoadModule(id, chunk_name, asset.GetSource(), error, caller).Push(*caller)) {
            ReportScriptError(error.source + " " + error.message);
            return false;
        }
        if (require_table && !caller->IsTable(-1)) {
            ReportScriptError("expected table export: " + asset.m_name);
            caller->Pop(1);
            return false;
        }
        return true;
    }

    /** @brief Route imports to engine modules or project script assets. */
    bool ScriptEnvironment::impl::Require(
        ScriptCallContext *caller, const std::string &requirer, const std::string &path
    ) {
        if (path.rfind(detail::ENGINE_MODULE_SCHEME, 0) == 0) {
            if (PushEngineModule(path, caller)) {
                return true;
            }
            ReportScriptError("require: no engine module named '" + path + "'");
            return false;
        }

        auto &asset_runtime = GetAssetRuntime();
        if (asset_runtime.asset_database == nullptr || asset_runtime.asset_manager == nullptr) {
            ReportScriptError("require: no asset database");
            return false;
        }

        auto resolved = ResolveRequirePath(requirer, path);
        if (resolved.empty()) return false;
        AssetPath asset_path{resolved};
        std::optional<GUID> guid = asset_runtime.asset_database->GetGUID(asset_path);
        if (!guid.has_value()) {
            AssetPath with_extension{resolved + ".asset"};
            guid = asset_runtime.asset_database->GetGUID(with_extension);
        }
        if (!guid.has_value()) {
            ReportScriptError("require: '" + path + "' is not a registered asset (" + resolved + ")");
            return false;
        }

        if (system.FindModule({guid->string()}).Push(*caller)) return true;

        Asset *asset = asset_runtime.asset_manager->LoadAssetImmediately(*guid);
        auto *script_asset = dynamic_cast<ScriptAsset *>(asset);
        if (script_asset == nullptr) {
            ReportScriptError("require: '" + resolved + "' is not a script asset");
            return false;
        }
        return PushAssetModule(*script_asset, false, caller);
    }

    /** @brief Install the framework import handler. */
    void ScriptEnvironment::impl::InstallRequire() {
        state->PushCallback(
            [](ScriptCallContext *L) -> int {
                const char *path = L->RequireString(1);
                auto *runtime = ScriptEnvironment::FromState(L);
                if (runtime == nullptr) {
                    L->Fail("require: the script runtime is gone");
                }

                const auto requirer = L->Caller();

                if (!runtime->pimpl->Require(L, requirer, path)) {
                    L->Fail("module '%s' not found", path);
                }
                return 1;
            },
            "require"
        );
        state->DefineGlobal("require");
    }

} // namespace Engine
