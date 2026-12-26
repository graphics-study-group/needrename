#include "ScriptSystem.h"

#include "Component/ScriptComponent.h"
#include "Asset/ScriptImporter.h"
#include "Render/RenderGraphFacade.h"
#include "Framework/Script/Asset/ScriptAsset.h"
#include "EmbeddedModules.h"
#include "ScriptBridge.h"

#include <AnnoRefl/reflection.h>
#include <Asset/AssetDatabase/AssetDatabase.h>
#include <Asset/AssetDatabase/AssetPath.h>
#include <Asset/AssetManager/AssetManager.h>
#include <Asset/AssetRuntime.h>
#include <Core/Functional/Time.h>
#include <Framework/Component/Component.h>
#include <Framework/Object/GameObject.h>
#include <Framework/SystemManager.h>
#include <Framework/World/Scene.h>
#include <Framework/World/WorldSystem.h>
#include <Render/FullRenderSystem.h>
#include <Render/Pipeline/RenderGraph/RenderGraph.h>
#include <Render/UserInterface/GUISystem.h>

#include <SDL3/SDL.h>

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Engine {

    namespace {

        /** @brief Attach a Luau traceback to a script failure. */
        int ScriptErrorHandler(lua_State *L) {
            const char *message = lua_tostring(L, 1);
            if (message == nullptr) {
                message = "(non-string error)";
            }
            luaL_traceback(L, L, message, 1);
            return 1;
        }

        /** @brief Log a script failure with its execution context. */
        void ReportScriptError(const std::string &message) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "[script] %s", message.c_str());
        }

        /** @brief Extract the base directory for relative imports. */
        std::string DirectoryOf(const std::string &path) {
            const size_t slash = path.find_last_of('/');
            return slash == std::string::npos ? std::string{} : path.substr(0, slash);
        }

        /** @brief Resolve a script import relative to its caller. */
        std::string ResolveRequirePath(const std::string &requirer, const std::string &path) {
            if (path.find("://") != std::string::npos) {
                return path;
            }
            std::string base = requirer;
            if (!base.empty() && base.front() == '@') {
                base.erase(base.begin());
            }
            std::string directory = DirectoryOf(base);
            std::string relative = path;
            while (relative.rfind("./", 0) == 0) {
                relative = relative.substr(2);
            }
            while (relative.rfind("../", 0) == 0) {
                relative = relative.substr(3);
                directory = DirectoryOf(directory);
            }
            return directory.empty() ? relative : directory + "/" + relative;
        }

    } // namespace

    /** @brief Connect framework assets and component instances to a shared script VM. */
    struct ScriptEnvironment::impl {
        ScriptVM &system;
        lua_State *state;

        /** @brief Attach the runtime to its host script system. */
        explicit impl(ScriptVM &scripts) : system(scripts), state(scripts.GetState()) {
        }

        /** @brief Identify the script class and asset associated with an instance. */
        struct InstanceInfo {
            std::string class_name{};
            std::string asset_name{};
        };

        std::unordered_map<ScriptInstanceHandle, InstanceInfo> instances{};

        std::unordered_map<GUID, int> module_refs{};
        std::unordered_map<GUID, bool> loading;
        std::unordered_map<std::string, int> engine_module_refs{};

        std::unordered_map<GUID, std::vector<ScriptPropertyDeclaration>> properties;
        uint64_t proxy_crossings{0};

        /** @brief Run a protected Luau call with traceback reporting. */
        bool Call(int argument_count, int result_count, const char *what) {
            const int function_index = lua_gettop(state) - argument_count;
            const int base = function_index - 1;

            lua_pushcfunction(state, ScriptErrorHandler, "Engine.ErrorHandler");
            lua_insert(state, function_index);

            const int status = lua_pcall(state, argument_count, result_count, function_index);
            if (status == 0) {
                lua_remove(state, function_index);
                return true;
            }

            const char *message = lua_tostring(state, -1);
            ReportScriptError(std::string{"in "} + what + ": " + (message != nullptr ? message : "(no message)"));
            lua_settop(state, base);
            return false;
        }

        /** @brief Push a built-in engine module. */
        bool PushEngineModule(const std::string &name) {
            const auto it = engine_module_refs.find(name);
            if (it == engine_module_refs.end()) {
                return false;
            }
            lua_getref(state, it->second);
            return lua_istable(state, -1);
        }

        /** @brief Load an asset class once per VM and push its cached table. */
        bool PushAssetModule(const ScriptAsset &asset, bool require_table = true) {
            const GUID guid = asset.GetGUID();
            const auto cached = module_refs.find(guid);
            if (cached != module_refs.end()) {
                lua_getref(state, cached->second);
                if (!require_table || lua_istable(state, -1)) return true;
                lua_pop(state, 1);
                return false;
            }
            if (!loading.emplace(guid, true).second) {
                ReportScriptError("Circular require: " + asset.m_name);
                return false;
            }
            struct Guard {
                impl &host;
                GUID key;
                ~Guard() { host.loading.erase(key); }
            } guard{*this, guid};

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

            if (!system.PushChunk(chunk_name, asset.GetSource())) {
                ReportScriptError(system.LastError());
                return false;
            }
            if (!Call(0, 1, chunk_name.c_str())) {
                return false;
            }
            if (lua_isnil(state, -1) || (require_table && !lua_istable(state, -1))) {
                ReportScriptError("invalid script export: " + asset.m_name);
                lua_pop(state, 1);
                return false;
            }

            const int reference = lua_ref(state, -1);
            module_refs[guid] = reference;
            return true;
        }

        /** @brief Route imports to engine modules or project script assets. */
        bool Require(const std::string &requirer, const std::string &path) {
            if (path.rfind(detail::ENGINE_MODULE_SCHEME, 0) == 0) {
                if (PushEngineModule(path)) {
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

            const std::string resolved = ResolveRequirePath(requirer, path);
            const std::string project_path =
                resolved.find("://") != std::string::npos ? resolved : std::string{"res://"} + resolved;
            AssetPath asset_path{project_path};
            std::optional<GUID> guid = asset_runtime.asset_database->GetGUID(asset_path);
            if (!guid.has_value()) {
                AssetPath with_extension{project_path + ".asset"};
                guid = asset_runtime.asset_database->GetGUID(with_extension);
                if (guid.has_value()) {
                    asset_path = with_extension;
                }
            }
            if (!guid.has_value()) {
                ReportScriptError("require: '" + path + "' is not a registered asset (" + resolved + ")");
                return false;
            }

            const auto cached = module_refs.find(*guid);
            if (cached != module_refs.end()) {
                lua_getref(state, cached->second);
                return true;
            }

            Asset *asset = asset_runtime.asset_manager->LoadAssetImmediately(*guid);
            auto *script_asset = dynamic_cast<ScriptAsset *>(asset);
            if (script_asset == nullptr) {
                ReportScriptError("require: '" + resolved + "' is not a script asset");
                return false;
            }
            return PushAssetModule(*script_asset, false);
        }

        void RegisterFacade(bool gameplay);
        void RegisterEngineModules();
        void InstallRequire();
    };

    /** @brief Expose framework services through the Engine global. */
    void ScriptEnvironment::impl::RegisterFacade(bool gameplay) {
        lua_newtable(state);
        const int facade_index = lua_gettop(state);

        lua_pushcfunction(
            state,
            [](lua_State *L) -> int {
                const char *message = luaL_checkstring(L, 1);
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "[script] %s", message);
                return 0;
            },
            "Engine.Log"
        );
        lua_newtable(state);
        lua_insert(state, -2);
        lua_setfield(state, -2, "Info");
        lua_setfield(state, facade_index, "Log");

        if (gameplay) {
        lua_pushcfunction(
            state,
            [](lua_State *L) -> int {
                auto *runtime = ScriptEnvironment::FromState(L);
                auto *time = runtime ? runtime->m_systems.TryGet<TimeSystem>() : nullptr;
                if (!time) luaL_errorL(L, "Engine.GetDeltaTime requires a TimeSystem");
                lua_pushnumber(L, time->GetDeltaTimeInSeconds());
                return 1;
            },
            "Engine.GetDeltaTime"
        );
        lua_newtable(state);
        lua_pushvalue(state, -2);
        lua_setfield(state, -2, "GetDeltaTime");
        lua_setfield(state, facade_index, "Time");
        lua_setfield(state, facade_index, "GetDeltaTime");

        lua_pushcfunction(
            state,
            [](lua_State *L) -> int {
                auto *game_object_ref = ScriptBridge::GetRef(L, 1);
                if (game_object_ref == nullptr || !std::any_cast<ObjectHandle>(&game_object_ref->identity)) {
                    luaL_errorL(L, "Engine.GetComponent expects a game object");
                }
                const char *class_name = luaL_checkstring(L, 2);
                GameObject *game_object = std::any_cast<ObjectHandle>(game_object_ref->identity).GetGameObject();
                if (game_object == nullptr) {
                    lua_pushnil(L);
                    return 1;
                }

                const bool multiple = lua_toboolean(L, 3);
                int count = 0;
                if (multiple) lua_newtable(L);
                const std::shared_ptr<const AnnoRefl::Type> requested = AnnoRefl::GetType(class_name);
                for (const ComponentHandle handle : game_object->m_components) {
                    Component *component = handle.GetComponent();
                    if (component == nullptr) {
                        continue;
                    }
                    const auto actual = AnnoRefl::GetTypeFromObject(*component);
                    bool matches = actual->GetName() == class_name;
                    if (!matches && requested != nullptr && actual->IsReflectable() && requested->IsReflectable()) {
                        auto requested_base = requested;
                        matches = actual->IsDerivedFrom(requested_base);
                    }
                    if (matches) {
                        ScriptBridge::PushComponent(L, handle);
                        if (!multiple) return 1;
                        lua_rawseti(L, -2, ++count);
                    }
                }
                if (!multiple) lua_pushnil(L);
                return 1;
            },
            "Engine.GetComponent"
        );
        lua_setfield(state, facade_index, "GetComponent");

        lua_pushcfunction(
            state,
            [](lua_State *L) -> int {
                auto *component_ref = ScriptBridge::GetRef(L, 1);
                if (component_ref == nullptr || !std::any_cast<ComponentHandle>(&component_ref->identity)) {
                    lua_pushnil(L);
                    return 1;
                }
                Component *component = std::any_cast<ComponentHandle>(component_ref->identity).GetComponent();
                if (component == nullptr) {
                    lua_pushnil(L);
                    return 1;
                }
                ScriptBridge::PushGameObject(L, component->GetParentGameObject()->GetHandle());
                return 1;
            },
            "Engine.GetGameObject"
        );
        lua_setfield(state, facade_index, "GetGameObject");

        }
        for (const char *name : {"CameraComponent", "ScriptComponent", "TransformComponent", "LightComponent", "RigidBodyComponent"}) {
            lua_pushfstring(state, "Engine::%s", name);
            lua_setfield(state, facade_index, name);
        }
        lua_pushvalue(state, facade_index);
        lua_setglobal(state, "Engine");
        lua_pop(state, 1);
    }

    /** @brief Cache ScriptBehaviour for engine imports. */
    void ScriptEnvironment::impl::RegisterEngineModules() {
        if (!system.PushChunk(std::string{"@"} + detail::SCRIPT_BEHAVIOUR_MODULE, detail::SCRIPT_BEHAVIOUR_SOURCE)) {
            throw std::runtime_error(system.LastError());
        }
        lua_pushcfunction(state, [](lua_State *vm) -> int {
            auto *ref = ScriptBridge::GetRef(vm, 1);
            const auto *owner = ref ? std::any_cast<ObjectHandle>(&ref->identity) : nullptr;
            auto *object = owner ? owner->GetGameObject() : nullptr;
            if (!object || !lua_istable(vm, 2)) luaL_errorL(vm, "expected owner and script module");
            auto *host = ScriptEnvironment::FromState(vm);
            lua_newtable(vm);
            int count = 0;
            for (auto handle : object->m_components) {
                auto *script = dynamic_cast<ScriptComponent *>(handle.GetComponent());
                if (!script || !script->m_script_asset.IsValid()) continue;
                auto &modules = host->pimpl->module_refs;
                const auto found = modules.find(script->m_script_asset.GetGUID());
                if (found == modules.end()) continue;
                lua_getref(vm, found->second);
                const bool matches = lua_rawequal(vm, 2, -1);
                lua_pop(vm, 1);
                if (!matches) continue;
                ScriptBridge::PushComponent(vm, handle);
                lua_pushcclosure(vm, [](lua_State *call) -> int {
                    auto *proxy = ScriptBridge::GetRef(call, lua_upvalueindex(1));
                    auto *id = proxy ? std::any_cast<ComponentHandle>(&proxy->identity) : nullptr;
                    auto *target = id ? dynamic_cast<ScriptComponent *>(id->GetComponent()) : nullptr;
                    if (!target || !target->IsRunning()) luaL_errorL(call, "script is not running");
                    lua_getref(call, target->GetInstanceHandle());
                    return 1;
                }, "ResolveScript", 1);
                lua_rawseti(vm, -2, ++count);
            }
            return 1;
        }, "FindScripts");
        if (!Call(1, 1, detail::SCRIPT_BEHAVIOUR_MODULE) || !lua_istable(state, -1)) {
            ReportScriptError("the engine base module did not return a table");
            lua_settop(state, 0);
            throw std::runtime_error("Cannot bind ScriptBehaviour");
        }
        const int reference = lua_ref(state, -1);
        lua_pop(state, 1);
        engine_module_refs[detail::SCRIPT_BEHAVIOUR_MODULE] = reference;
        if (!system.PushChunk("@engine://Script", detail::SCRIPT_SOURCE) || !Call(0, 1, "engine://Script"))
            throw std::runtime_error("Cannot load engine://Script");
        engine_module_refs["engine://Script"] = lua_ref(state, -1);
        lua_pop(state, 1);
        lua_newtable(state);
        engine_module_refs["engine://Types"] = lua_ref(state, -1);
        lua_pop(state, 1);
    }

    /** @brief Install the framework import handler. */
    void ScriptEnvironment::impl::InstallRequire() {
        lua_pushcfunction(
            state,
            [](lua_State *L) -> int {
                const char *path = luaL_checkstring(L, 1);
                auto *runtime = ScriptEnvironment::FromState(L);
                if (runtime == nullptr) {
                    luaL_errorL(L, "require: the script runtime is gone");
                }

                std::string requirer{};
                lua_Debug debug{};
                if (lua_getinfo(L, 1, "s", &debug) != 0 && debug.source != nullptr) {
                    requirer = debug.source;
                }

                if (!runtime->pimpl->Require(requirer, path)) {
                    luaL_errorL(L, "module '%s' not found", path);
                }
                return 1;
            },
            "require"
        );
        lua_setglobal(state, "require");
    }

    /** @brief Find the runtime associated with a Luau state. */
    ScriptEnvironment *ScriptEnvironment::FromState(lua_State *state) noexcept {
        return static_cast<ScriptEnvironment *>(lua_callbacks(state)->userdata);
    }

    /** @brief Install framework bindings before sealing the VM. */
    ScriptEnvironment::ScriptEnvironment(SystemManager &systems, bool gameplay) :
        m_systems(systems), pimpl(std::make_unique<impl>(m_vm)) {
        lua_State *L = pimpl->state;
        ScriptBridge::BindHandles(L);
        pimpl->RegisterFacade(gameplay);
        pimpl->RegisterEngineModules();
        pimpl->InstallRequire();

        m_vm.Seal();
        lua_callbacks(L)->userdata = this;
    }

    /** @brief Release the runtime's references to script objects. */
    ScriptEnvironment::~ScriptEnvironment() {
        if (pimpl == nullptr) {
            return;
        }
        for (const auto &[handle, info] : pimpl->instances) {
            lua_unref(pimpl->state, handle);
        }
        pimpl->instances.clear();
        for (const auto &[guid, reference] : pimpl->module_refs) {
            lua_unref(pimpl->state, reference);
        }
        pimpl->module_refs.clear();
        for (const auto &[name, reference] : pimpl->engine_module_refs) {
            lua_unref(pimpl->state, reference);
        }
        pimpl->engine_module_refs.clear();

        lua_callbacks(pimpl->state)->userdata = nullptr;
        pimpl->state = nullptr;
    }

    /** @brief Return the shared Luau state. */
    lua_State *ScriptEnvironment::GetState() const noexcept {
        return pimpl->state;
    }

    /** @brief Report an error from a framework binding. */
    void ScriptEnvironment::ReportError(const std::string &message) const {
        ReportScriptError(message);
    }

    /** @brief Return the number of accesses across the proxy boundary. */
    uint64_t ScriptEnvironment::GetProxyCrossingCount() const noexcept {
        return pimpl->proxy_crossings;
    }

    /** @brief Count a crossing between Luau and a host proxy. */
    void ScriptEnvironment::IncrementProxyCrossingCount() noexcept {
        pimpl->proxy_crossings++;
    }

    /** @brief Start a fresh count of proxy crossings. */
    void ScriptEnvironment::ResetProxyCrossingCount() noexcept {
        pimpl->proxy_crossings = 0;
    }

    /** @brief Read the property schema and defaults from a script class. */
    bool ScriptEnvironment::ReadPropertyDeclarations(
        const ScriptAsset &asset, std::vector<ScriptPropertyDeclaration> &out
    ) {
        out.clear();
        lua_State *L = pimpl->state;
        const int base = lua_gettop(L);

        if (!pimpl->PushAssetModule(asset)) {
            lua_settop(L, base);
            return false;
        }

        lua_getfield(L, -1, "Properties");
        if (!lua_istable(L, -1)) {
            lua_settop(L, base);
            return true;
        }
        const int properties_index = lua_gettop(L);

        lua_pushnil(L);
        while (lua_next(L, properties_index) != 0) {
            if (lua_type(L, -2) != LUA_TSTRING || !lua_istable(L, -1)) {
                lua_pop(L, 1);
                continue;
            }

            ScriptPropertyDeclaration declaration{};
            declaration.name = lua_tostring(L, -2);

            lua_getfield(L, -1, "kind");
            const char *kind_name = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
            if (std::strcmp(kind_name, "number") == 0) {
                declaration.kind = ScriptPropertyValue::Kind::Number;
            } else if (std::strcmp(kind_name, "string") == 0) {
                declaration.kind = ScriptPropertyValue::Kind::String;
            } else if (std::strcmp(kind_name, "bool") == 0) {
                declaration.kind = ScriptPropertyValue::Kind::Bool;
            } else if (std::strcmp(kind_name, "vector") == 0) {
                declaration.kind = ScriptPropertyValue::Kind::Vector;
            } else if (std::strcmp(kind_name, "asset") == 0) {
                declaration.kind = ScriptPropertyValue::Kind::Asset;
            } else if (std::strcmp(kind_name, "object") == 0) {
                declaration.kind = ScriptPropertyValue::Kind::ObjectHandle;
            } else if (std::strcmp(kind_name, "component") == 0) {
                declaration.kind = ScriptPropertyValue::Kind::ComponentHandle;
            } else if (std::strcmp(kind_name, "enum") == 0) {
                declaration.kind = ScriptPropertyValue::Kind::Enum;
            }
            lua_pop(L, 1);

            lua_getfield(L, -1, "default");
            const int default_index = lua_gettop(L);
            if (!ScriptBridge::ReadPropertyValue(L, default_index, declaration.kind, declaration.default_value)) {
                const char *message = lua_tostring(L, -1);
                ReportScriptError(
                    "property '" + declaration.name + "' of " + asset.m_name
                    + " declares an unusable default: " + (message != nullptr ? message : "?")
                );
                declaration.default_value = ScriptPropertyValue{};
            }
            lua_settop(L, default_index - 1);

            out.push_back(std::move(declaration));
            lua_pop(L, 1);
        }

        lua_settop(L, base);
        return true;
    }

    /** @brief Cache property declarations on first access to an asset. */
    const std::vector<ScriptPropertyDeclaration> &ScriptEnvironment::Properties(const ScriptAsset &asset) {
        auto [it, inserted] = pimpl->properties.try_emplace(asset.GetGUID());
        if (inserted) ReadPropertyDeclarations(asset, it->second);
        return it->second;
    }

    /** @brief Push the class table for a script asset. */
    bool ScriptEnvironment::PushAssetClass(ScriptAsset &asset) {
        return pimpl->PushAssetModule(asset);
    }

    /** @brief Bind a component to a script instance with scene overrides and class defaults. */
    ScriptInstanceHandle ScriptEnvironment::Instantiate(ScriptAsset &asset, ScriptComponent &component) {
        lua_State *L = pimpl->state;
        const int base = lua_gettop(L);

        if (!pimpl->PushAssetModule(asset)) {
            lua_settop(L, base);
            return k_invalid_script_instance;
        }
        const int class_index = lua_gettop(L);

        lua_newtable(L);
        const int instance_index = lua_gettop(L);

        lua_createtable(L, 0, 1);
        // Keep the cached module untouched even if it was required before attachment.
        lua_pushvalue(L, class_index);
        if (!pimpl->PushEngineModule(detail::SCRIPT_BEHAVIOUR_MODULE)) {
            lua_settop(L, base);
            return k_invalid_script_instance;
        }
        lua_pushcclosure(L, [](lua_State *vm) -> int {
            lua_pushvalue(vm, 2);
            lua_gettable(vm, lua_upvalueindex(1));
            if (lua_isnil(vm, -1)) {
                lua_pushvalue(vm, 2);
                lua_gettable(vm, lua_upvalueindex(2));
            }
            return 1;
        }, "ScriptBehaviour.index", 2);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, instance_index);

        ScriptBridge::PushComponent(L, component.GetHandle());
        lua_setfield(L, instance_index, "component");
        ScriptBridge::PushGameObject(L, component.GetParentGameObject()->GetHandle());
        lua_setfield(L, instance_index, "gameObject");

        const std::string class_name = asset.m_class_name.empty() ? asset.m_name : asset.m_class_name;
        lua_pushlstring(L, class_name.data(), class_name.size());
        lua_setfield(L, instance_index, "__class");

        for (const auto &declaration : Properties(asset)) {
            const ScriptPropertyValue *stored = component.m_properties.Find(declaration.name);
            ScriptBridge::PushPropertyValue(L, stored && stored->kind == declaration.kind ? *stored : declaration.default_value);
            lua_setfield(L, instance_index, declaration.name.c_str());
        }

        lua_pushvalue(L, instance_index);
        const ScriptInstanceHandle handle = lua_ref(L, -1);
        lua_settop(L, base);

        pimpl->instances[handle] = impl::InstanceInfo{
            .class_name = class_name,
            .asset_name = asset.m_name,
        };
        return handle;
    }

    /** @brief Run OnStop and release the instance reference. */
    void ScriptEnvironment::DestroyInstance(ScriptInstanceHandle instance, bool started) {
        const auto it = pimpl->instances.find(instance);
        if (it == pimpl->instances.end()) {
            return;
        }

        lua_State *L = pimpl->state;
        const int base = lua_gettop(L);
        lua_getref(L, instance);
        if (started && lua_istable(L, -1)) {
            lua_getfield(L, -1, "OnStop");
            if (lua_isfunction(L, -1)) {
                lua_pushvalue(L, -2);
                pimpl->Call(1, 0, it->second.asset_name.c_str());
            }
        }
        lua_settop(L, base);

        lua_unref(L, instance);
        pimpl->instances.erase(it);
    }

    /** @brief Dispatch a lifecycle callback on a live instance. */
    bool ScriptEnvironment::CallCallback(ScriptInstanceHandle instance, const char *callback_name) {
        const auto it = pimpl->instances.find(instance);
        if (it == pimpl->instances.end()) {
            return false;
        }

        lua_State *L = pimpl->state;
        const int base = lua_gettop(L);
        lua_getref(L, instance);
        if (!lua_istable(L, -1)) {
            lua_settop(L, base);
            return false;
        }
        lua_getfield(L, -1, callback_name);
        if (!lua_isfunction(L, -1)) {
            lua_settop(L, base);
            return true;
        }
        lua_pushvalue(L, -2);
        const bool ok = pimpl->Call(1, 0, it->second.asset_name.c_str());
        lua_settop(L, base);
        return ok;
    }

    /** @brief Apply a property value to a live instance. */
    bool ScriptEnvironment::ReadProperty(ScriptInstanceHandle instance, const ScriptPropertyDeclaration &property, ScriptPropertyValue &value) {
        if (!pimpl->instances.contains(instance)) return false;
        auto *vm = pimpl->state;
        const int base = lua_gettop(vm);
        lua_getref(vm, instance);
        lua_getfield(vm, -1, property.name.c_str());
        const bool ok = ScriptBridge::ReadPropertyValue(vm, lua_gettop(vm), property.kind, value);
        lua_settop(vm, base);
        return ok;
    }

    bool ScriptEnvironment::PushProperty(
        ScriptInstanceHandle instance, const std::string &name, const ScriptPropertyValue &value
    ) {
        if (!pimpl->instances.contains(instance)) {
            return false;
        }
        lua_State *L = pimpl->state;
        const int base = lua_gettop(L);
        lua_getref(L, instance);
        if (!lua_istable(L, -1)) {
            lua_settop(L, base);
            return false;
        }
        ScriptBridge::PushPropertyValue(L, value);
        lua_setfield(L, -2, name.c_str());
        lua_settop(L, base);
        return true;
    }

    /** @brief Look up the class name associated with an instance. */
    const std::string &ScriptEnvironment::GetInstanceClassName(ScriptInstanceHandle instance) const {
        static const std::string EMPTY{};
        const auto it = pimpl->instances.find(instance);
        return it == pimpl->instances.end() ? EMPTY : it->second.class_name;
    }

    /** @brief Dispatch a method to matching script components in the main scene. */
    uint32_t ScriptEnvironment::InvokeByClassName(
        const std::string &class_name, const std::string &method, const std::vector<ScriptValue> &args
    ) {
        auto world = m_systems.TryGet<WorldSystem>();
        if (world == nullptr) {
            return 0;
        }

        // Callbacks can destroy components during dispatch.
        std::vector<ScriptInstanceHandle> targets{};
        for (const auto &component : world->GetMainSceneRef().GetComponents()) {
            auto *script = dynamic_cast<ScriptComponent *>(component.get());
            if (script == nullptr || !script->IsRunning()) {
                continue;
            }
            if (script->GetScriptClassName() != class_name) {
                continue;
            }
            targets.push_back(script->GetInstanceHandle());
        }

        uint32_t invoked = 0;
        for (const ScriptInstanceHandle instance : targets) {
            if (!pimpl->instances.contains(instance)) {
                continue;
            }
            lua_State *L = pimpl->state;
            const int base = lua_gettop(L);
            lua_getref(L, instance);
            if (!lua_istable(L, -1)) {
                lua_settop(L, base);
                continue;
            }
            lua_getfield(L, -1, method.c_str());
            if (!lua_isfunction(L, -1)) {
                lua_settop(L, base);
                continue;
            }
            lua_pushvalue(L, -2);
            int argument_count = 1;
            for (const auto &argument : args) {
                ScriptBridge::PushScriptValue(L, argument);
                argument_count++;
            }
            if (pimpl->Call(argument_count, 0, method.c_str())) {
                invoked++;
            }
            lua_settop(L, base);
        }
        return invoked;
    }
    ScriptEnvironment &ScriptSystem::Game() {
        if (!m_game) m_game = std::make_unique<ScriptEnvironment>(m_systems, true);
        return *m_game;
    }

    ScriptEnvironment *ScriptSystem::ActiveGame() {
        return m_playing ? &Game() : nullptr;
    }

    ScriptEnvironment &ScriptSystem::Pipeline() {
        if (!m_pipeline) m_pipeline = std::make_unique<ScriptEnvironment>(m_systems, false);
        return *m_pipeline;
    }

    ScriptEnvironment &ScriptSystem::Inspection() {
        if (m_playing) return Game();
        if (!m_editor) m_editor = std::make_unique<ScriptEnvironment>(m_systems, false);
        return *m_editor;
    }

    void ScriptSystem::BeginPlay(Scene &scene) {
        if (m_playing) return;
        m_playing = true;
        for (const auto &component : scene.GetComponents()) {
            if (auto *script = dynamic_cast<ScriptComponent *>(component.get())) script->PrepareInstance();
        }
    }

    void ScriptSystem::EndPlay(Scene &scene) {
        if (!m_playing) return;
        for (const auto &component : scene.GetComponents()) {
            if (auto *script = dynamic_cast<ScriptComponent *>(component.get())) script->StopInstance();
        }
        m_playing = false;
        m_game.reset();
    }
} // namespace Engine
