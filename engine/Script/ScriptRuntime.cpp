#include "ScriptRuntime.h"

#include "Asset/ScriptAsset.h"
#include "Component/ScriptComponent.h"
#include "Import/ScriptImporter.h"
#include "Render/RenderGraphFacade.h"
#include "ScriptBaseModule.h"
#include "ScriptBridge.h"

#include <AnnoRefl/reflection.h>
#include <Asset/AssetDatabase/AssetDatabase.h>
#include <Asset/AssetDatabase/AssetPath.h>
#include <Asset/AssetManager/AssetManager.h>
#include <Asset/AssetRuntime.h>
#include <Framework/Component/Component.h>
#include <Framework/MainClass.h>
#include <Framework/Object/GameObject.h>
#include <Framework/World/Scene.h>
#include <Framework/World/WorldSystem.h>
#include <Render/FullRenderSystem.h>
#include <Render/Pipeline/RenderGraph/RenderGraph.h>
#include <Render/UserInterface/GUISystem.h>

#include <SDL3/SDL.h>

#include "lua.h"
#include "luacode.h"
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
    // Registered by ScriptReflectionRegistration.cpp: this module's own types.
    extern "C" void RegisterScriptTypes();

    namespace {
        ScriptRuntime *g_runtime{nullptr};

        /// @brief Message handler that appends a traceback, so an error names its source.
        int ScriptErrorHandler(lua_State *L) {
            const char *message = lua_tostring(L, 1);
            if (message == nullptr) {
                message = "(non-string error)";
            }
            luaL_traceback(L, L, message, 1);
            return 1;
        }

        void ReportScriptError(const std::string &message) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "[script] %s", message.c_str());
        }

        /// @brief The directory part of a `res://a/b.luau` path.
        std::string DirectoryOf(const std::string &path) {
            const size_t slash = path.find_last_of('/');
            return slash == std::string::npos ? std::string{} : path.substr(0, slash);
        }

        /// @brief Resolve a require path against the requiring chunk's own path.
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

        /// @brief Compile a source into a registry reference to its function.
        int CompileToReference(lua_State *L, const std::string &source, const std::string &chunk_name) {
            size_t bytecode_size = 0;
            char *bytecode = luau_compile(source.data(), source.size(), nullptr, &bytecode_size);
            if (bytecode == nullptr || bytecode_size == 0) {
                ReportScriptError("cannot compile " + chunk_name);
                return 0;
            }
            const int status = luau_load(L, chunk_name.c_str(), bytecode, bytecode_size, 0);
            std::free(bytecode);
            if (status != 0) {
                ReportScriptError(std::string{"cannot compile "} + chunk_name + ": " + lua_tostring(L, -1));
                lua_pop(L, 1);
                return 0;
            }
            const int reference = lua_ref(L, -1);
            lua_pop(L, 1);
            return reference;
        }
    } // namespace

    struct ScriptRuntime::impl {
        lua_State *state{nullptr};

        /// @brief A live instance: its class name and the asset it came from.
        struct InstanceInfo {
            std::string class_name{};
            std::string asset_name{};
        };

        std::unordered_map<ScriptInstanceHandle, InstanceInfo> instances{};

        /// @brief Module tables by asset GUID: one execution per asset per VM.
        std::unordered_map<GUID, int> module_refs{};
        /// @brief Engine-preloaded module tables by their `engine://` name.
        std::unordered_map<std::string, int> engine_module_refs{};

        uint64_t proxy_crossings{0};

        /**
         * @brief Call the function (with `argument_count` arguments above it).
         *
         * A traceback handler is the only error function: a script error is reported
         * with its source, and the stack returns to where it was before the call.
         * @return False when the call failed (the error has been reported).
         */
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

        /// @brief Push the engine-preloaded base module; false with nothing pushed.
        bool PushEngineModule(const std::string &name) {
            const auto it = engine_module_refs.find(name);
            if (it == engine_module_refs.end()) {
                return false;
            }
            lua_getref(state, it->second);
            return lua_istable(state, -1);
        }

        /// @brief Make a class table inherit the engine base class, if it has no metatable.
        void ChainToBaseClass() {
            if (lua_getmetatable(state, -1)) {
                lua_pop(state, 1);
                return;
            }
            if (!PushEngineModule(detail::SCRIPT_BEHAVIOUR_MODULE)) {
                return;
            }
            lua_createtable(state, 0, 1);
            lua_pushvalue(state, -2); // the base module
            lua_setfield(state, -2, "__index");
            lua_setmetatable(state, -3);
            lua_pop(state, 1);
        }

        /**
         * @brief Push the class table of a script asset, executing it once per VM.
         *
         * @return False with nothing pushed when the source does not compile or does
         *         not return a table.
         */
        bool PushAssetModule(ScriptAsset &asset) {
            const GUID guid = asset.GetGUID();
            const auto cached = module_refs.find(guid);
            if (cached != module_refs.end()) {
                lua_getref(state, cached->second);
                return lua_istable(state, -1);
            }

            // Name the chunk by the asset's project path, so a relative `require`
            // inside it resolves against the folder the asset lives in. An asset that
            // is not persisted yet (an import in progress) has no path to report.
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
                    // Not in the database: keep the asset-name chunk name.
                }
            }

            const int function_ref = CompileToReference(state, asset.GetSource(), chunk_name);
            if (function_ref == 0) {
                return false;
            }

            lua_getref(state, function_ref);
            lua_unref(state, function_ref);
            if (!Call(0, 1, chunk_name.c_str())) {
                return false;
            }
            if (!lua_istable(state, -1)) {
                ReportScriptError("script " + asset.m_name + " did not return a class table");
                lua_pop(state, 1);
                return false;
            }

            ChainToBaseClass();
            // lua_ref does not pop: the class table stays for the caller.
            const int reference = lua_ref(state, -1);
            module_refs[guid] = reference;
            return true;
        }

        /// @brief Resolve and push the module for a require path.
        bool Require(const std::string &requirer, const std::string &path) {
            // The base module is versioned with the DLL, not with the project's assets.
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
            // A chunk with no project path (an asset being imported) cannot anchor a
            // relative path; the require is reported rather than thrown.
            const std::string project_path =
                resolved.find("://") != std::string::npos ? resolved : std::string{"res://"} + resolved;
            AssetPath asset_path{project_path};
            std::optional<GUID> guid = asset_runtime.asset_database->GetGUID(asset_path);
            if (!guid.has_value()) {
                // A project script is stored as `<name>.asset`; a require names it
                // without the extension, so try the stored spelling too.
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
            return PushAssetModule(*script_asset);
        }

        void OpenLibrary(lua_CFunction open_function, const char *name) {
            lua_pushcfunction(state, open_function, name);
            lua_pushstring(state, name);
            lua_call(state, 1, 0);
        }

        void RegisterFacade();
        void RegisterEngineModules();
        void InstallRequire();
    };

    // --- impl: bootstrap -------------------------------------------------

    void ScriptRuntime::impl::RegisterFacade() {
        lua_newtable(state); // facade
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
        lua_setfield(state, facade_index, "Log");

        lua_pushcfunction(
            state,
            [](lua_State *L) -> int {
                auto *game_object_ref = static_cast<ScriptBridge::ScriptObjectRef *>(lua_touserdata(L, 1));
                if (game_object_ref == nullptr
                    || game_object_ref->root_kind != ScriptBridge::ScriptObjectRef::RootKind::GameObject) {
                    luaL_errorL(L, "Engine.GetComponent expects a game object");
                }
                const char *class_name = luaL_checkstring(L, 2);
                GameObject *game_object = game_object_ref->object.GetGameObject();
                if (game_object == nullptr) {
                    lua_pushnil(L);
                    return 1;
                }

                const std::shared_ptr<const AnnoRefl::Type> requested = AnnoRefl::GetType(class_name);
                for (const ComponentHandle handle : game_object->m_components) {
                    Component *component = handle.GetComponent();
                    if (component == nullptr) {
                        continue;
                    }
                    const auto actual = AnnoRefl::GetTypeFromObject(*component);
                    bool matches = actual->GetName() == class_name;
                    if (!matches && requested != nullptr && actual->IsReflectable() && requested->IsReflectable()) {
                        // Asking for a base class finds the derived component too.
                        auto requested_base = requested;
                        matches = actual->IsDerivedFrom(requested_base);
                    }
                    if (matches) {
                        ScriptBridge::PushComponent(L, handle);
                        return 1;
                    }
                }
                lua_pushnil(L);
                return 1;
            },
            "Engine.GetComponent"
        );
        lua_setfield(state, facade_index, "GetComponent");

        lua_pushcfunction(
            state,
            [](lua_State *L) -> int {
                auto *component_ref = static_cast<ScriptBridge::ScriptObjectRef *>(lua_touserdata(L, 1));
                if (component_ref == nullptr
                    || component_ref->root_kind != ScriptBridge::ScriptObjectRef::RootKind::Component) {
                    lua_pushnil(L);
                    return 1;
                }
                Component *component = component_ref->component.GetComponent();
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

        lua_pushvalue(state, facade_index);
        lua_setglobal(state, "Engine");
        lua_pop(state, 1);
    }

    void ScriptRuntime::impl::RegisterEngineModules() {
        const int function_ref = CompileToReference(
            state, detail::SCRIPT_BEHAVIOUR_SOURCE, std::string{"@"} + detail::SCRIPT_BEHAVIOUR_MODULE
        );
        if (function_ref == 0) {
            return;
        }
        lua_getref(state, function_ref);
        lua_unref(state, function_ref);
        if (!Call(0, 1, detail::SCRIPT_BEHAVIOUR_MODULE) || !lua_istable(state, -1)) {
            ReportScriptError("the engine base module did not return a table");
            lua_settop(state, 0);
            return;
        }
        const int reference = lua_ref(state, -1);
        lua_pop(state, 1);
        engine_module_refs[detail::SCRIPT_BEHAVIOUR_MODULE] = reference;
    }

    void ScriptRuntime::impl::InstallRequire() {
        lua_pushcfunction(
            state,
            [](lua_State *L) -> int {
                const char *path = luaL_checkstring(L, 1);
                auto *runtime = ScriptRuntime::TryGetInstance();
                if (runtime == nullptr) {
                    luaL_errorL(L, "require: the script runtime is gone");
                }

                // The requiring chunk's own source is the base for relative paths.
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

    // --- runtime ---------------------------------------------------------

    void ScriptRuntime::Initialize() {
        if (g_runtime != nullptr) {
            throw std::logic_error("ScriptRuntime::Initialize called twice");
        }
        // The VM is only created once the whole registry exists, this module's types
        // included: a script must never see a partial registry.
        RegisterScriptTypes();
        // A script asset is a project asset, and the importer is in the framework:
        // the module claims its extension at bootstrap instead.
        ScriptImporter::Register();
        // The framework's level loader asks this factory for a pipeline script's
        // graph; the framework cannot link the module that builds it.
        MainClass::SetPipelineScriptFactory(
            [](RenderSystem &system,
               AssetRef pipeline_script,
               RGTextureHandle &present_handle,
               const MainClass::PipelineBuildOptions &build_options) -> std::unique_ptr<RenderGraph> {
                auto *asset = pipeline_script.as<ScriptAsset>();
                if (asset == nullptr) {
                    return nullptr;
                }
                auto gui = MainClass::GetInstance()->TryGetSystem<GUISystem>();
                // The script reads host configuration as ordinary fields; the framework's
                // option struct is the only place that knows how this frame is configured.
                PipelineScriptOptions options{};
                options.background_r = build_options.background_r;
                options.background_g = build_options.background_g;
                options.background_b = build_options.background_b;
                options.diagnostic_skip = build_options.diagnostic_skip;
                options.gui_overlay = build_options.gui_overlay;
                std::string error{};
                std::unique_ptr<RenderGraph> graph = RenderPipelineScript::BuildFromAsset(
                    system, *asset, build_options.gui_overlay ? gui : nullptr, present_handle, error, options
                );
                if (graph == nullptr) {
                    SDL_LogCritical(SDL_LOG_CATEGORY_RENDER, "[script] pipeline build failed: %s", error.c_str());
                }
                return graph;
            }
        );
        g_runtime = new ScriptRuntime();
    }

    void ScriptRuntime::Shutdown() {
        delete g_runtime;
        g_runtime = nullptr;
    }

    bool ScriptRuntime::IsInitialized() noexcept {
        return g_runtime != nullptr;
    }

    ScriptRuntime &ScriptRuntime::GetInstance() {
        if (g_runtime == nullptr) {
            throw std::logic_error("ScriptRuntime is not initialized");
        }
        return *g_runtime;
    }

    ScriptRuntime *ScriptRuntime::TryGetInstance() noexcept {
        return g_runtime;
    }

    ScriptRuntime::ScriptRuntime() : pimpl(std::make_unique<impl>()) {
        pimpl->state = luaL_newstate();
        if (pimpl->state == nullptr) {
            throw std::runtime_error("ScriptRuntime: cannot create the Luau state");
        }

        // A safe stdlib subset: the language, its tables, math, strings and the native
        // vector type. No `debug` (it reaches into the VM's internals) and no `os`.
        lua_State *L = pimpl->state;
        pimpl->OpenLibrary(luaopen_base, "");
        pimpl->OpenLibrary(luaopen_coroutine, LUA_COLIBNAME);
        pimpl->OpenLibrary(luaopen_table, LUA_TABLIBNAME);
        pimpl->OpenLibrary(luaopen_string, LUA_STRLIBNAME);
        pimpl->OpenLibrary(luaopen_bit32, LUA_BITLIBNAME);
        pimpl->OpenLibrary(luaopen_math, LUA_MATHLIBNAME);
        pimpl->OpenLibrary(luaopen_utf8, LUA_UTF8LIBNAME);
        pimpl->OpenLibrary(luaopen_vector, LUA_VECLIBNAME);

        ScriptBridge::InitializeProxy(L);
        pimpl->RegisterFacade();
        pimpl->RegisterEngineModules();
        pimpl->InstallRequire();

        // Sandbox last: it freezes every table in the globals (including the libraries
        // and the facade), so the engine's own globals have to be in place first. From
        // here a script cannot retune the standard library or the engine surface it
        // shares with every other instance in the VM.
        luaL_sandbox(L);
    }

    ScriptRuntime::~ScriptRuntime() {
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

        ScriptBridge::ShutdownProxy();
        lua_close(pimpl->state);
        pimpl->state = nullptr;
    }

    lua_State *ScriptRuntime::GetState() const noexcept {
        return pimpl->state;
    }

    int ScriptRuntime::CompileChunk(const std::string &source, const std::string &chunk_name) {
        return CompileToReference(pimpl->state, source, chunk_name);
    }

    void ScriptRuntime::ReleaseReference(int reference) noexcept {
        if (reference != 0 && pimpl != nullptr && pimpl->state != nullptr) {
            lua_unref(pimpl->state, reference);
        }
    }

    bool CompileScriptSource(const std::string &source, const std::string &chunk_name, std::string &error) {
        lua_State *L = luaL_newstate();
        if (L == nullptr) {
            error = "cannot create a Luau state";
            return false;
        }
        size_t bytecode_size = 0;
        char *bytecode = luau_compile(source.data(), source.size(), nullptr, &bytecode_size);
        if (bytecode == nullptr || bytecode_size == 0) {
            std::free(bytecode);
            lua_close(L);
            error = "the compiler rejected the source";
            return false;
        }
        const int status = luau_load(L, chunk_name.c_str(), bytecode, bytecode_size, 0);
        std::free(bytecode);
        if (status != 0) {
            const char *message = lua_tostring(L, -1);
            error = message != nullptr ? message : "loading the chunk failed";
            lua_close(L);
            return false;
        }
        lua_close(L);
        return true;
    }

    void ScriptRuntime::ReportError(const std::string &message) const {
        ReportScriptError(message);
    }

    uint64_t ScriptRuntime::GetProxyCrossingCount() const noexcept {
        return pimpl->proxy_crossings;
    }

    void ScriptRuntime::IncrementProxyCrossingCount() noexcept {
        pimpl->proxy_crossings++;
    }

    void ScriptRuntime::ResetProxyCrossingCount() noexcept {
        pimpl->proxy_crossings = 0;
    }

    bool ScriptRuntime::ReadPropertyDeclarations(ScriptAsset &asset, std::vector<ScriptPropertyDeclaration> &out) {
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
            // Stack: ..., properties, key, value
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
            // Drop the default (and any error message it left) so the key stays on
            // top for lua_next.
            lua_settop(L, default_index - 1);

            out.push_back(std::move(declaration));
            lua_pop(L, 1);
        }

        lua_settop(L, base);
        return true;
    }

    bool ScriptRuntime::PushAssetClass(ScriptAsset &asset) {
        return pimpl->PushAssetModule(asset);
    }

    ScriptInstanceHandle ScriptRuntime::Instantiate(ScriptAsset &asset, ScriptComponent &component) {
        lua_State *L = pimpl->state;
        const int base = lua_gettop(L);

        if (!pimpl->PushAssetModule(asset)) {
            lua_settop(L, base);
            return k_invalid_script_instance;
        }
        const int class_index = lua_gettop(L);

        lua_newtable(L); // instance
        const int instance_index = lua_gettop(L);

        lua_createtable(L, 0, 1); // the instance's metatable
        lua_pushvalue(L, class_index);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, instance_index);

        // The engine-side handles the base class exposes.
        ScriptBridge::PushComponent(L, component.GetHandle());
        lua_setfield(L, instance_index, "component");
        ScriptBridge::PushGameObject(L, component.GetParentGameObject()->GetHandle());
        lua_setfield(L, instance_index, "gameObject");

        const std::string class_name = asset.m_class_name.empty() ? asset.m_name : asset.m_class_name;
        lua_pushlstring(L, class_name.data(), class_name.size());
        lua_setfield(L, instance_index, "__class");

        // Declared properties: class defaults, overridden by what the scene stored.
        for (const auto &declaration : asset.GetDeclaredProperties()) {
            const ScriptPropertyValue *stored = component.m_properties.Find(declaration.name);
            ScriptBridge::PushPropertyValue(L, stored != nullptr ? *stored : declaration.default_value);
            lua_setfield(L, instance_index, declaration.name.c_str());
        }

        lua_pushvalue(L, instance_index);
        // The registry reference is the instance handle: it identifies the instance table.
        const ScriptInstanceHandle handle = lua_ref(L, -1);
        lua_settop(L, base);

        pimpl->instances[handle] = impl::InstanceInfo{
            .class_name = class_name,
            .asset_name = asset.m_name,
        };
        return handle;
    }

    void ScriptRuntime::DestroyInstance(ScriptInstanceHandle instance) {
        const auto it = pimpl->instances.find(instance);
        if (it == pimpl->instances.end()) {
            return;
        }

        // The stop callback runs while the VM is alive, so a script can still touch
        // engine state during scene teardown.
        lua_State *L = pimpl->state;
        const int base = lua_gettop(L);
        lua_getref(L, instance);
        if (lua_istable(L, -1)) {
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

    bool ScriptRuntime::CallCallback(ScriptInstanceHandle instance, const char *callback_name) {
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
            // The callback is optional.
            lua_settop(L, base);
            return true;
        }
        lua_pushvalue(L, -2); // self
        const bool ok = pimpl->Call(1, 0, it->second.asset_name.c_str());
        lua_settop(L, base);
        return ok;
    }

    bool ScriptRuntime::PushProperty(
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

    const std::string &ScriptRuntime::GetInstanceClassName(ScriptInstanceHandle instance) const {
        static const std::string EMPTY{};
        const auto it = pimpl->instances.find(instance);
        return it == pimpl->instances.end() ? EMPTY : it->second.class_name;
    }

    uint32_t ScriptRuntime::InvokeByClassName(
        const std::string &class_name, const std::string &method, const std::vector<ScriptValue> &args
    ) {
        auto world = MainClass::GetInstance()->TryGetSystem<WorldSystem>();
        if (world == nullptr) {
            return 0;
        }

        // Collect first: a script may destroy components while it runs.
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
            lua_pushvalue(L, -2); // self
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
} // namespace Engine
