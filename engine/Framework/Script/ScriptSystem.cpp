#include "ScriptSystem.h"
#include <Script/Binding/ScriptBindingRegistry.h>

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
        int ScriptErrorHandler(ScriptCallContext *L) {
            const char *message = L->String(1);
            if (message == nullptr) {
                message = "(non-string error)";
            }
            L->Traceback( message, 1);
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
        ScriptBindingRegistry bindings;
        ScriptBridge::ProxyHooks hooks{};
        ScriptVM &system;
        ScriptCallContext *state;

        /** @brief Attach the runtime to its host script system. */
        explicit impl(ScriptVM &scripts) : system(scripts), state(scripts.Context()) {
        }

        std::weak_ptr<void> lifetime;
        std::unordered_map<GUID, ScriptModule> module_refs{};
        std::unordered_map<GUID, bool> loading;
        std::unordered_map<std::string, ScriptModule> engine_module_refs{};

        std::unordered_map<GUID, std::vector<ScriptPropertyDeclaration>> properties;
        uint64_t proxy_crossings{0};

        /** @brief Run a protected Luau call with traceback reporting. */
        bool Call(int argument_count, int result_count, const char *what) {
            const int function_index = state->Top() - argument_count;
            const int base = function_index - 1;

            state->PushCallback(ScriptErrorHandler, "Engine.ErrorHandler");
            state->Insert(function_index);

            const int status = state->ProtectedCall(argument_count, result_count, function_index);
            if (status == 0) {
                state->Remove(function_index);
                return true;
            }

            const char *message = state->String(-1);
            ReportScriptError(std::string{"in "} + what + ": " + (message != nullptr ? message : "(no message)"));
            state->Restore(base);
            return false;
        }

        /** @brief Push a built-in engine module. */
        bool PushEngineModule(const std::string &name) {
            const auto it = engine_module_refs.find(name);
            if (it == engine_module_refs.end()) {
                return false;
            }
            it->second.Push(*state);
            return state->IsTable(-1);
        }

        /** @brief Load an asset class once per VM and push its cached table. */
        bool PushAssetModule(const ScriptAsset &asset, bool require_table = true) {
            const GUID guid = asset.GetGUID();
            const auto cached = module_refs.find(guid);
            if (cached != module_refs.end()) {
                cached->second.Push(*state);
                if (!require_table || state->IsTable(-1)) return true;
                state->Pop(1);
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
            if (state->IsNil(-1) || (require_table && !state->IsTable(-1))) {
                ReportScriptError("invalid script export: " + asset.m_name);
                state->Pop(1);
                return false;
            }

            ScriptModule reference(*state, lifetime, state->Reference(-1));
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
                cached->second.Push(*state);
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
        state->NewTable();
        const int facade_index = state->Top();

        state->PushCallback([](ScriptCallContext *L) -> int {
                const char *message = L->RequireString(1);
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "[script] %s", message);
                return 0;
            },
            "Engine.Log"
        );
        state->NewTable();
        state->Insert(-2);
        state->WriteField(-2, "Info");
        state->WriteField(facade_index, "Log");

        if (gameplay) {
        state->PushCallback([](ScriptCallContext *L) -> int {
                auto *runtime = ScriptEnvironment::FromState(L);
                auto *time = runtime ? runtime->m_systems.TryGet<TimeSystem>() : nullptr;
                if (!time) L->Fail("Engine.GetDeltaTime requires a TimeSystem");
                L->PushNumber(time->GetDeltaTimeInSeconds());
                return 1;
            },
            "Engine.GetDeltaTime"
        );
        state->NewTable();
        state->Copy(-2);
        state->WriteField(-2, "GetDeltaTime");
        state->WriteField(facade_index, "Time");
        state->WriteField(facade_index, "GetDeltaTime");

        state->PushCallback([](ScriptCallContext *L) -> int {
                auto *game_object_ref = ScriptBridge::GetRef(L, 1);
                if (game_object_ref == nullptr || !std::any_cast<ObjectHandle>(&game_object_ref->identity)) {
                    L->Fail("Engine.GetComponent expects a game object");
                }
                const char *class_name = L->RequireString(2);
                GameObject *game_object = std::any_cast<ObjectHandle>(game_object_ref->identity).GetGameObject();
                if (game_object == nullptr) {
                    L->PushNil();
                    return 1;
                }

                const bool multiple = L->Boolean(3);
                int count = 0;
                if (multiple) L->NewTable();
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
                        L->WriteIndex(-2, ++count);
                    }
                }
                if (!multiple) L->PushNil();
                return 1;
            },
            "Engine.GetComponent"
        );
        state->WriteField(facade_index, "GetComponent");

        state->PushCallback([](ScriptCallContext *L) -> int {
                auto *component_ref = ScriptBridge::GetRef(L, 1);
                if (component_ref == nullptr || !std::any_cast<ComponentHandle>(&component_ref->identity)) {
                    L->PushNil();
                    return 1;
                }
                Component *component = std::any_cast<ComponentHandle>(component_ref->identity).GetComponent();
                if (component == nullptr) {
                    L->PushNil();
                    return 1;
                }
                ScriptBridge::PushGameObject(L, component->GetParentGameObject()->GetHandle());
                return 1;
            },
            "Engine.GetGameObject"
        );
        state->WriteField(facade_index, "GetGameObject");

        }
        for (const char *name : {"CameraComponent", "ScriptComponent", "TransformComponent", "LightComponent", "RigidBodyComponent"}) {
            state->Format("Engine::%s", name);
            state->WriteField(facade_index, name);
        }
        state->Copy(facade_index);
        state->DefineGlobal("Engine");
        state->Pop(1);
    }

    /** @brief Cache ScriptBehaviour for engine imports. */
    void ScriptEnvironment::impl::RegisterEngineModules() {
        if (!system.PushChunk(std::string{"@"} + detail::SCRIPT_BEHAVIOUR_MODULE, detail::SCRIPT_BEHAVIOUR_SOURCE)) {
            throw std::runtime_error(system.LastError());
        }
        state->PushCallback([](ScriptCallContext *vm) -> int {
            auto *ref = ScriptBridge::GetRef(vm, 1);
            const auto *owner = ref ? std::any_cast<ObjectHandle>(&ref->identity) : nullptr;
            auto *object = owner ? owner->GetGameObject() : nullptr;
            if (!object || !vm->IsTable(2)) vm->Fail("expected owner and script module");
            auto *host = ScriptEnvironment::FromState(vm);
            vm->NewTable();
            int count = 0;
            for (auto handle : object->m_components) {
                auto *script = dynamic_cast<ScriptComponent *>(handle.GetComponent());
                if (!script || !script->m_script_asset.IsValid()) continue;
                auto &modules = host->pimpl->module_refs;
                const auto found = modules.find(script->m_script_asset.GetGUID());
                if (found == modules.end()) continue;
                found->second.Push(*vm);
                const bool matches = vm->Same(2, -1);
                vm->Pop(1);
                if (!matches) continue;
                ScriptBridge::PushComponent(vm, handle);
                vm->PushCallback([](ScriptCallContext *call) -> int {
                    auto *proxy = ScriptBridge::GetRef(call, ScriptCallContext::Capture(1));
                    auto *id = proxy ? std::any_cast<ComponentHandle>(&proxy->identity) : nullptr;
                    auto *target = id ? dynamic_cast<ScriptComponent *>(id->GetComponent()) : nullptr;
                    if (!target || !target->IsRunning()) call->Fail("script is not running");
                    target->GetInstanceHandle().Push(*call);
                    return 1;
                }, "ResolveScript", 1);
                vm->WriteIndex(-2, ++count);
            }
            return 1;
        }, "FindScripts");
        if (!Call(1, 1, detail::SCRIPT_BEHAVIOUR_MODULE) || !state->IsTable(-1)) {
            ReportScriptError("the engine base module did not return a table");
            state->Restore(0);
            throw std::runtime_error("Cannot bind ScriptBehaviour");
        }
        ScriptModule reference(*state, lifetime, state->Reference(-1));
        state->Pop(1);
        engine_module_refs[detail::SCRIPT_BEHAVIOUR_MODULE] = reference;
        if (!system.PushChunk("@engine://Script", detail::SCRIPT_SOURCE) || !Call(0, 1, "engine://Script"))
            throw std::runtime_error("Cannot load engine://Script");
        engine_module_refs["engine://Script"] = ScriptModule(*state, lifetime, state->Reference(-1));
        state->Pop(1);
        state->NewTable();
        engine_module_refs["engine://Types"] = ScriptModule(*state, lifetime, state->Reference(-1));
        state->Pop(1);
    }

    /** @brief Install the framework import handler. */
    void ScriptEnvironment::impl::InstallRequire() {
        state->PushCallback([](ScriptCallContext *L) -> int {
                const char *path = L->RequireString(1);
                auto *runtime = ScriptEnvironment::FromState(L);
                if (runtime == nullptr) {
                    L->Fail("require: the script runtime is gone");
                }

                const auto requirer = L->Caller();

                if (!runtime->pimpl->Require(requirer, path)) {
                    L->Fail("module '%s' not found", path);
                }
                return 1;
            },
            "require"
        );
        state->DefineGlobal("require");
    }

    /** @brief Find the runtime associated with a Luau state. */
    ScriptEnvironment *ScriptEnvironment::FromState(ScriptCallContext *state) noexcept {
        return static_cast<ScriptEnvironment *>(state->Host());
    }

    /** @brief Install framework bindings before sealing the VM. */
    ScriptEnvironment::ScriptEnvironment(SystemManager &systems, bool gameplay) :
        m_systems(systems), pimpl(std::make_unique<impl>(m_vm)) {
        ScriptCallContext *L = pimpl->state;
        pimpl->lifetime = Lifetime();
        ScriptBridge::BindHandles(L, pimpl->hooks, pimpl->bindings);
        pimpl->RegisterFacade(gameplay);
        pimpl->RegisterEngineModules();
        pimpl->InstallRequire();

        m_vm.Seal();
        L->Host() = this;
    }

    /** @brief Release the runtime's references to script objects. */
    ScriptEnvironment::~ScriptEnvironment() {
        if (pimpl == nullptr) {
            return;
        }
        pimpl->module_refs.clear();
        pimpl->engine_module_refs.clear();

        pimpl->state->Host() = nullptr;
        pimpl->state = nullptr;
    }

    /** @brief Return the shared Luau state. */
    ScriptCallContext *ScriptEnvironment::Context() const noexcept {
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
        ScriptCallContext *L = pimpl->state;
        const int base = L->Top();

        if (!pimpl->PushAssetModule(asset)) {
            L->Restore(base);
            return false;
        }

        L->ReadField(-1, "Properties");
        if (!L->IsTable(-1)) {
            L->Restore(base);
            return true;
        }
        const int properties_index = L->Top();

        L->PushNil();
        while (L->Next(properties_index) != 0) {
            if (L->Type(-2) != ScriptCallContext::Kind::String || !L->IsTable(-1)) {
                L->Pop(1);
                continue;
            }

            ScriptPropertyDeclaration declaration{};
            declaration.name = L->String(-2);

            L->ReadField(-1, "kind");
            const char *kind_name = L->IsString(-1) ? L->String(-1) : "";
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
            L->Pop(1);

            L->ReadField(-1, "default");
            const int default_index = L->Top();
            if (!ScriptBridge::ReadPropertyValue(L, default_index, declaration.kind, declaration.default_value)) {
                const char *message = L->String(-1);
                ReportScriptError(
                    "property '" + declaration.name + "' of " + asset.m_name
                    + " declares an unusable default: " + (message != nullptr ? message : "?")
                );
                declaration.default_value = ScriptPropertyValue{};
            }
            L->Restore(default_index - 1);

            out.push_back(std::move(declaration));
            L->Pop(1);
        }

        L->Restore(base);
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
    ScriptInstance ScriptEnvironment::Instantiate(ScriptAsset &asset, ScriptComponent &component) {
        ScriptCallContext *L = pimpl->state;
        const int base = L->Top();

        if (!pimpl->PushAssetModule(asset)) {
            L->Restore(base);
            return ScriptInstance{};
        }
        const int class_index = L->Top();

        L->NewTable();
        const int instance_index = L->Top();

        L->CreateTable(0, 1);
        // Keep the cached module untouched even if it was required before attachment.
        L->Copy(class_index);
        if (!pimpl->PushEngineModule(detail::SCRIPT_BEHAVIOUR_MODULE)) {
            L->Restore(base);
            return ScriptInstance{};
        }
        L->PushCallback([](ScriptCallContext *vm) -> int {
            vm->Copy(2);
            vm->ReadKey(ScriptCallContext::Capture(1));
            if (vm->IsNil(-1)) {
                vm->Copy(2);
                vm->ReadKey(ScriptCallContext::Capture(2));
            }
            return 1;
        }, "ScriptBehaviour.index", 2);
        L->WriteField(-2, "__index");
        L->SetMetatable(instance_index);

        ScriptBridge::PushComponent(L, component.GetHandle());
        L->WriteField(instance_index, "component");
        ScriptBridge::PushGameObject(L, component.GetParentGameObject()->GetHandle());
        L->WriteField(instance_index, "gameObject");

        for (const auto &declaration : Properties(asset)) {
            const ScriptPropertyValue *stored = component.m_properties.Find(declaration.name);
            ScriptBridge::PushPropertyValue(L, stored && stored->kind == declaration.kind ? *stored : declaration.default_value);
            L->WriteField(instance_index, declaration.name.c_str());
        }

        L->Copy(instance_index);
        ScriptInstance instance(*L, Lifetime(), L->Reference(-1));
        L->Restore(base);
        return instance;
    }

    void ScriptEnvironment::DestroyInstance(ScriptInstance instance, bool started) {
        if (started) CallCallback(instance, "OnStop");
    }

    /** @brief Dispatch a lifecycle callback on a live instance. */
    bool ScriptEnvironment::CallCallback(ScriptInstance instance, const char *callback_name) {
        if (!instance.BelongsTo(*pimpl->state)) {
            return false;
        }

        ScriptCallContext *L = pimpl->state;
        const int base = L->Top();
        instance.Push(*L);
        if (!L->IsTable(-1)) {
            L->Restore(base);
            return false;
        }
        L->ReadField(-1, callback_name);
        if (!L->IsFunction(-1)) {
            L->Restore(base);
            return true;
        }
        L->Copy(-2);
        const bool ok = pimpl->Call(1, 0, callback_name);
        L->Restore(base);
        return ok;
    }

    /** @brief Apply a property value to a live instance. */
    bool ScriptEnvironment::ReadProperty(ScriptInstance instance, const ScriptPropertyDeclaration &property, ScriptPropertyValue &value) {
        if (!instance.BelongsTo(*pimpl->state)) return false;
        auto *vm = pimpl->state;
        const int base = vm->Top();
        instance.Push(*vm);
        vm->ReadField(-1, property.name.c_str());
        const bool ok = ScriptBridge::ReadPropertyValue(vm, vm->Top(), property.kind, value);
        vm->Restore(base);
        return ok;
    }

    bool ScriptEnvironment::PushProperty(
        ScriptInstance instance, const std::string &name, const ScriptPropertyValue &value
    ) {
        if (!instance.BelongsTo(*pimpl->state)) {
            return false;
        }
        ScriptCallContext *L = pimpl->state;
        const int base = L->Top();
        instance.Push(*L);
        if (!L->IsTable(-1)) {
            L->Restore(base);
            return false;
        }
        ScriptBridge::PushPropertyValue(L, value);
        L->WriteField(-2, name.c_str());
        L->Restore(base);
        return true;
    }

    bool ScriptEnvironment::CallPublic(const ScriptComponent &component, const std::string &method,
        const std::vector<ScriptValue> &args) {
        auto *vm = pimpl->state;
        const int base = vm->Top();
        if (!component.IsRunning() || !component.GetInstanceHandle().Push(*vm)) return false;
        vm->ReadField(-1, "Public");
        if (vm->IsTable(-1)) {
            vm->ReadField(-1, method.c_str());
            if (vm->IsFunction(-1)) {
                vm->Copy(base + 1);
                for (const auto &arg : args) ScriptBridge::PushScriptValue(vm, arg);
                bool ok = pimpl->Call(static_cast<int>(args.size()) + 1, 0, method.c_str());
                vm->Restore(base);
                return ok;
            }
        }
        vm->Restore(base);
        return false;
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
