#include "EmbeddedModules.h"
#include <AnnoRefl/reflection.h>
#include <Core/Functional/Time.h>
#include <Framework/Object/GameObject.h>
#include <Framework/Script/Component/ScriptComponent.h>
#include <Framework/Script/Private/ScriptEnvironmentImpl.h>
#include <Framework/SystemManager.h>
#include <SDL3/SDL.h>

namespace Engine {
    using detail::ReportScriptError;
    /** @brief Expose framework services through the Engine global. */
    void ScriptEnvironment::impl::RegisterFacade(bool gameplay) {
        state->NewTable();
        const int facade_index = state->Top();

        state->PushCallback(
            [](ScriptCallContext *L) -> int {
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

        state->NewTable();
        for (const auto &[key, code] : std::initializer_list<std::pair<const char *, SDL_Scancode>>{
                 {"W", SDL_SCANCODE_W},
                 {"A", SDL_SCANCODE_A},
                 {"S", SDL_SCANCODE_S},
                 {"D", SDL_SCANCODE_D},
                 {"Space", SDL_SCANCODE_SPACE}
             }) {
            state->PushNumber(code);
            state->WriteField(-2, key);
        }
        state->WriteField(facade_index, "Key");
        if (gameplay) {
            state->NewTable();
            state->PushCallback(
                [](ScriptCallContext *vm) -> int {
                    int count{};
                    auto *keys = SDL_GetKeyboardState(&count);
                    double key = vm->RequireNumber(1);
                    if (!(key >= 0 && key < count) || key != static_cast<int>(key)) vm->Fail("invalid key");
                    vm->PushBoolean(keys && keys[static_cast<int>(key)]);
                    return 1;
                },
                "Engine.Input.IsKeyDown"
            );
            state->WriteField(-2, "IsKeyDown");
            state->WriteField(facade_index, "Input");
            state->PushCallback(
                [](ScriptCallContext *L) -> int {
                    auto *runtime = ScriptEnvironment::FromState(L);
                    auto *time = runtime ? runtime->m_systems.TryGet<TimeSystem>() : nullptr;
                    if (!time) L->Fail("Engine.Time.GetDeltaTime requires a TimeSystem");
                    L->PushNumber(time->GetDeltaTimeInSeconds());
                    return 1;
                },
                "Engine.Time.GetDeltaTime"
            );
            state->NewTable();
            state->Copy(-2);
            state->WriteField(-2, "GetDeltaTime");
            state->WriteField(facade_index, "Time");
            state->Pop(1);

            state->PushCallback(
                [](ScriptCallContext *L) -> int {
                    auto *game_object_ref = ScriptBridge::GetRef(L, 1);
                    if (game_object_ref == nullptr || !std::any_cast<ObjectHandle>(&game_object_ref->identity)) {
                        L->Fail("Engine.GetComponent expects a game object");
                    }
                    const char *class_name = nullptr;
                    auto *host = ScriptEnvironment::FromState(L);
                    for (const auto &[name, token] : host->pimpl->component_tokens) {
                        token.Push(*L);
                        const bool match = L->Same(-1, 2);
                        L->Pop(1);
                        if (match) {
                            class_name = name.c_str();
                            break;
                        }
                    }
                    if (!class_name) L->Fail("expected a component token");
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

            state->PushCallback(
                [](ScriptCallContext *L) -> int {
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
        for (const char *name : detail::COMPONENT_NAMES) {
            state->NewTable();
            component_tokens.emplace(
                std::string("Engine::") + name, ScriptTable(*state, lifetime, state->Reference(-1))
            );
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
        state->PushCallback(
            [](ScriptCallContext *vm) -> int {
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
                    if (!host->m_vm.FindModule({script->m_script_asset.GetGUID().string()}).Push(*vm)) continue;
                    const bool matches = vm->Same(2, -1);
                    vm->Pop(1);
                    if (!matches) continue;
                    ScriptBridge::PushComponent(vm, handle);
                    vm->PushCallback(
                        [](ScriptCallContext *call) -> int {
                            auto *proxy = ScriptBridge::GetRef(call, ScriptCallContext::Capture(1));
                            auto *id = proxy ? std::any_cast<ComponentHandle>(&proxy->identity) : nullptr;
                            auto *target = id ? dynamic_cast<ScriptComponent *>(id->GetComponent()) : nullptr;
                            if (!target || !target->IsRunning()) call->Fail("script is not running");
                            target->GetInstanceHandle().Push(*call);
                            return 1;
                        },
                        "ResolveScript",
                        1
                    );
                    vm->WriteIndex(-2, ++count);
                }
                return 1;
            },
            "FindScripts"
        );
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
        if (!system.PushChunk("@engine://Types", detail::TYPES_SOURCE) || !Call(0, 1, "engine://Types"))
            throw std::runtime_error("Cannot load engine://Types");
        engine_module_refs["engine://Types"] = ScriptModule(*state, lifetime, state->Reference(-1));
        state->Pop(1);
    }

} // namespace Engine
