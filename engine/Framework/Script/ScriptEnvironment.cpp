#include "EmbeddedModules.h"
#include <Framework/Object/GameObject.h>
#include <Framework/Script/Component/ScriptComponent.h>
#include <Framework/Script/Private/ScriptEnvironmentImpl.h>
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstring>

namespace Engine {
    using detail::ReportScriptError;
    namespace {

        /** @brief Attach a Luau traceback to a script failure. */
        int ScriptErrorHandler(ScriptCallContext *L) {
            const char *message = L->String(1);
            if (message == nullptr) {
                message = "(non-string error)";
            }
            L->Traceback(message, 1);
            return 1;
        }

    } // namespace
    /** @brief Log a script failure with its execution context. */
    void detail::ReportScriptError(const std::string &message) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "[script] %s", message.c_str());
    }

    /** @brief Run a protected Luau call with traceback reporting. */
    bool ScriptEnvironment::impl::Call(int argument_count, int result_count, const char *what) {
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

    /** @brief Find the runtime associated with a Luau state. */
    ScriptEnvironment *ScriptEnvironment::FromState(ScriptCallContext *state) noexcept {
        return static_cast<ScriptEnvironment *>(state->Host());
    }

    /** @brief Install framework bindings before sealing the VM. */
    ScriptEnvironment::ScriptEnvironment(
        SystemManager &systems, ScriptEnvironmentKind kind, std::shared_ptr<ScriptBytecodeCache> cache
    ) : m_vm(std::move(cache)), m_systems(systems), pimpl(std::make_unique<impl>(m_vm)) {
        ScriptCallContext *L = pimpl->state;
        pimpl->lifetime = Lifetime();
        ScriptBridge::BindHandles(L, pimpl->hooks, pimpl->bindings);
        if (kind != ScriptEnvironmentKind::Pipeline) {
            pimpl->RegisterFacade(kind == ScriptEnvironmentKind::Game);
            pimpl->RegisterEngineModules();
        }
        pimpl->InstallRequire();

        m_vm.Seal();
        L->Host() = this;
    }

    /** @brief Release the runtime's references to script objects. */
    ScriptEnvironment::~ScriptEnvironment() {
        if (pimpl == nullptr) {
            return;
        }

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
            const bool absent = L->IsNil(-1);
            if (!absent) ReportScriptError(asset.m_name + " Properties must be a table");
            L->Restore(base);
            return absent;
        }
        const int properties_index = L->Top();

        L->PushNil();
        while (L->Next(properties_index) != 0) {
            if (L->Type(-2) != ScriptCallContext::Kind::String || !L->IsTable(-1)) {
                ReportScriptError(asset.m_name + " requires named property descriptors");
                L->Restore(base);
                out.clear();
                return false;
            }

            ScriptPropertyDeclaration declaration{};
            declaration.name = L->String(-2);
            if (declaration.name == "gameObject" || declaration.name == "component" || declaration.name == "Properties"
                || declaration.name == "Public") {
                ReportScriptError("Reserved property name " + declaration.name);
                L->Restore(base);
                out.clear();
                return false;
            }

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

            L->ReadField(-1, "description");
            if (L->Type(-1) == ScriptCallContext::Kind::String) declaration.description = L->String(-1);
            L->Pop(1);
            L->ReadField(-1, "min");
            if (L->Type(-1) == ScriptCallContext::Kind::Number) declaration.minimum = L->Number(-1);
            L->Pop(1);
            L->ReadField(-1, "max");
            if (L->Type(-1) == ScriptCallContext::Kind::Number) declaration.maximum = L->Number(-1);
            L->Pop(1);
            L->ReadField(-1, "default");
            const int default_index = L->Top();
            if (!ScriptBridge::ReadPropertyValue(L, default_index, declaration.kind, declaration.default_value)) {
                const char *message = L->String(-1);
                ReportScriptError(
                    "property '" + declaration.name + "' of " + asset.m_name
                    + " declares an unusable default: " + (message != nullptr ? message : "?")
                );
                L->Restore(base);
                out.clear();
                return false;
            }
            L->Restore(default_index - 1);

            if (!declaration.Accepts(declaration.default_value)) {
                ReportScriptError("Invalid default for " + declaration.name);
                L->Restore(base);
                out.clear();
                return false;
            }
            out.push_back(std::move(declaration));
            L->Pop(1);
        }

        std::sort(out.begin(), out.end(), [](const auto &a, const auto &b) { return a.name < b.name; });
        L->Restore(base);
        return true;
    }

    /** @brief Cache property declarations on first access to an asset. */
    const std::vector<ScriptPropertyDeclaration> &ScriptEnvironment::Properties(const ScriptAsset &asset) {
        auto [it, inserted] = pimpl->properties.try_emplace(asset.GetGUID());
        if (inserted && !ReadPropertyDeclarations(asset, it->second)) {
            pimpl->properties.erase(it);
            static const std::vector<ScriptPropertyDeclaration> EMPTY;
            return EMPTY;
        }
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
        L->PushCallback(
            [](ScriptCallContext *vm) -> int {
                vm->Copy(2);
                vm->ReadKey(ScriptCallContext::Capture(1));
                if (vm->IsNil(-1)) {
                    vm->Copy(2);
                    vm->ReadKey(ScriptCallContext::Capture(2));
                }
                return 1;
            },
            "ScriptBehaviour.index",
            2
        );
        L->WriteField(-2, "__index");
        L->SetMetatable(instance_index);

        ScriptBridge::PushComponent(L, component.GetHandle());
        L->WriteField(instance_index, "component");
        ScriptBridge::PushGameObject(L, component.GetParentGameObject()->GetHandle());
        L->WriteField(instance_index, "gameObject");

        const auto &schema = Properties(asset);
        if (!pimpl->properties.contains(asset.GetGUID())) {
            L->Restore(base);
            return {};
        }
        for (const auto &declaration : schema) {
            const ScriptPropertyValue *stored = component.m_properties.Find(declaration.name);
            ScriptBridge::PushPropertyValue(
                L, stored && declaration.Accepts(*stored) ? *stored : declaration.default_value
            );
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

    /** @brief Read a live field without modifying the serialized override. */
    bool ScriptEnvironment::ReadProperty(
        ScriptInstance instance, const ScriptPropertyDeclaration &property, ScriptPropertyValue &value
    ) {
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

    bool ScriptEnvironment::CallPublic(
        const ScriptComponent &component, const std::string &method, const std::vector<ScriptValue> &args
    ) {
        auto *vm = pimpl->state;
        const int base = vm->Top();
        if (!component.IsRunning() || !component.GetInstanceHandle().Push(*vm)) return false;
        vm->ReadField(-1, "Public");
        if (vm->IsTable(-1)) {
            vm->ReadField(-1, method.c_str());
            if (vm->IsFunction(-1)) {
                vm->Copy(base + 1);
                for (const auto &arg : args)
                    if (!m_vm.PushValue(arg)) {
                        vm->Restore(base);
                        return false;
                    }
                bool ok = pimpl->Call(static_cast<int>(args.size()) + 1, 0, method.c_str());
                vm->Restore(base);
                return ok;
            }
        }
        vm->Restore(base);
        return false;
    }

} // namespace Engine
