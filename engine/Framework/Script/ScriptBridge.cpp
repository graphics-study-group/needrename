#include <Script/Binding/ScriptBindingRegistry.h>
#include <Core/Math/Transform.h>
#include "ScriptBridge.h"

#include "ScriptSystem.h"

#include <AnnoRefl/reflection.h>
#include <Framework/Component/Component.h>
#include <Framework/Object/GameObject.h>
#include <Framework/World/Scene.h>

#include <SDL3/SDL.h>




#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine::ScriptBridge {
    using namespace AnnoRefl;
    namespace {
        /** @brief Assign a scene handle from a compatible proxy or nil. */
        template <typename THandle, typename TGetter>
        bool WriteHandle(ScriptCallContext *L, int index, Var &target, TGetter getter) {
            if (L->IsNil(index)) {
                target.Set<THandle>(THandle{});
                return true;
            }
            auto *ref = GetRef(L, index);
            if (ref == nullptr) {
                L->Format("expected an engine object for %s, got %s",
                    target.GetType()->GetName().c_str(),
                    DescribeLuaValue(L, index).c_str()
                );
                return false;
            }
            const THandle handle = getter(*ref);
            if (!handle.IsValid()) {
                L->Format("the engine object passed for %s refers to a different kind", target.GetType()->GetName().c_str()
                );
                return false;
            }
            target.Set<THandle>(handle);
            return true;
        }
    } // namespace

    /** @brief Push a typed component property into Luau. */
    void PushPropertyValue(ScriptCallContext *L, const ScriptPropertyValue &value) {
        switch (value.kind) {
        case ScriptPropertyValue::Kind::Number:
            L->PushNumber(value.number);
            return;
        case ScriptPropertyValue::Kind::String:
        case ScriptPropertyValue::Kind::Enum:
            L->PushBytes(value.text.data(), value.text.size());
            return;
        case ScriptPropertyValue::Kind::Bool:
            L->PushBoolean(value.boolean ? 1 : 0);
            return;
        case ScriptPropertyValue::Kind::Vector:
            L->PushVector(value.vector.x, value.vector.y, value.vector.z);
            return;
        case ScriptPropertyValue::Kind::Asset:
            L->PushString(value.asset.string().c_str());
            return;
        case ScriptPropertyValue::Kind::ObjectHandle:
            PushGameObject(L, value.object);
            return;
        case ScriptPropertyValue::Kind::ComponentHandle:
            PushComponent(L, value.component);
            return;
        case ScriptPropertyValue::Kind::None:
        default:
            L->PushNil();
            return;
        }
    }

    /** @brief Read a script value according to its declared property kind. */
    bool ReadPropertyValue(ScriptCallContext *L, int index, ScriptPropertyValue::Kind kind, ScriptPropertyValue &out) {
        // A nil default represents an empty scene or asset reference.
        if (L->IsNil(index)) {
            switch (kind) {
            case ScriptPropertyValue::Kind::ObjectHandle:
                out = ScriptPropertyValue::MakeObjectHandle(ObjectHandle{});
                return true;
            case ScriptPropertyValue::Kind::ComponentHandle:
                out = ScriptPropertyValue::MakeComponentHandle(ComponentHandle{});
                return true;
            case ScriptPropertyValue::Kind::Asset:
                out = ScriptPropertyValue::MakeAsset(GUID::Nil());
                return true;
            default:
                break;
            }
        }
        switch (kind) {
        case ScriptPropertyValue::Kind::Number:
            if (!L->IsNumber(index)) {
                L->Format("expected number, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeNumber(L->Number(index));
            return true;
        case ScriptPropertyValue::Kind::String: {
            size_t length = 0;
            const char *text = L->Bytes(index, &length);
            if (text == nullptr) {
                L->Format("expected string, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeString(std::string{text, length});
            return true;
        }
        case ScriptPropertyValue::Kind::Enum: {
            size_t length = 0;
            const char *text = L->Bytes(index, &length);
            if (text == nullptr) {
                L->Format("expected an enum value name, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeEnum(std::string{text, length});
            return true;
        }
        case ScriptPropertyValue::Kind::Bool:
            if (!L->IsBoolean(index)) {
                L->Format("expected boolean, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeBool(L->Boolean(index) != 0);
            return true;
        case ScriptPropertyValue::Kind::Vector:
            if (!L->IsVector(index)) {
                L->Format("expected vector, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeVector(
                glm::vec3{L->Vector(index)[0], L->Vector(index)[1], L->Vector(index)[2]}
            );
            return true;
        case ScriptPropertyValue::Kind::Asset: {
            size_t length = 0;
            const char *text = L->Bytes(index, &length);
            if (text == nullptr) {
                L->Format("expected an asset GUID, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeAsset(GUID{std::string{text, length}});
            return true;
        }
        case ScriptPropertyValue::Kind::ObjectHandle: {
            auto *ref = GetRef(L, index);
            if (ref == nullptr || !std::any_cast<ObjectHandle>(&ref->identity)) {
                L->Format("expected a game object, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeObjectHandle(std::any_cast<ObjectHandle>(ref->identity));
            return true;
        }
        case ScriptPropertyValue::Kind::ComponentHandle: {
            auto *ref = GetRef(L, index);
            if (ref == nullptr || !std::any_cast<ComponentHandle>(&ref->identity)) {
                L->Format("expected a component, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeComponentHandle(std::any_cast<ComponentHandle>(ref->identity));
            return true;
        }
        case ScriptPropertyValue::Kind::None:
        default:
            L->PushString("unsupported property kind");
            return false;
        }
    }

    /** @brief Push a callback value onto the Luau stack. */
    void PushScriptValue(ScriptCallContext *L, const ScriptValue &value) {
        switch (value.kind) {
        case ScriptValue::Kind::Bool:
            L->PushBoolean(value.boolean ? 1 : 0);
            return;
        case ScriptValue::Kind::Number:
            L->PushNumber(value.number);
            return;
        case ScriptValue::Kind::String:
            L->PushBytes(value.text.data(), value.text.size());
            return;
        case ScriptValue::Kind::Vector:
            L->PushVector(value.vector.x, value.vector.y, value.vector.z);
            return;
        case ScriptValue::Kind::None:
        default:
            L->PushNil();
            return;
        }
    }

    /** @brief Convert a Luau callback result to a host value. */
    bool ReadScriptValue(ScriptCallContext *L, int index, ScriptValue &out) {
        switch (L->Type(index)) {
        case ScriptCallContext::Kind::Boolean:
            out = ScriptValue::MakeBool(L->Boolean(index) != 0);
            return true;
        case ScriptCallContext::Kind::Number:
            out = ScriptValue::MakeNumber(L->Number(index));
            return true;
        case ScriptCallContext::Kind::String: {
            size_t length = 0;
            const char *text = L->Bytes(index, &length);
            out = ScriptValue::MakeString(std::string{text, length});
            return true;
        }
        case ScriptCallContext::Kind::Vector:
            out = ScriptValue::MakeVector(
                glm::vec3{L->Vector(index)[0], L->Vector(index)[1], L->Vector(index)[2]}
            );
            return true;
        case ScriptCallContext::Kind::Nil:
            out = ScriptValue{};
            return true;
        default:
            L->Format("unsupported argument type %s", DescribeLuaValue(L, index).c_str());
            return false;
        }
    }

    /** @brief Expose a game object through its scene handle. */
    void PushGameObject(ScriptCallContext *L, ObjectHandle handle) {
        if (!handle.IsValid() || handle.GetGameObject() == nullptr) {
            L->PushNil();
            return;
        }
        ScriptObjectRef ref{};
        ref.identity = handle;
        ref.resolve = [handle]() -> ScriptObjectRef::Target {
            auto *object = handle.GetGameObject();
            if (!object) return {};
            return {GetTypeFromObject(*object), object};
        };
        PushObject(L, std::move(ref), "Engine::GameObject");
    }

    /** @brief Expose a component through its scene handle. */
    void PushComponent(ScriptCallContext *L, ComponentHandle handle) {
        if (!handle.IsValid() || handle.GetComponent() == nullptr) {
            L->PushNil();
            return;
        }
        ScriptObjectRef ref{};
        ref.identity = handle;
        ref.resolve = [handle]() -> ScriptObjectRef::Target {
            auto *object = handle.GetComponent();
            if (!object) return {};
            return {GetTypeFromObject(*object), object};
        };
        PushObject(L, std::move(ref), GetTypeFromObject(*handle.GetComponent())->GetName());
    }

    /** @brief Register scene handle conversions with the reflection bridge. */
    void BindHandles(ScriptCallContext *L, ProxyHooks &hooks, ScriptBindingRegistry &registry) {
#include <meta_core/meta_core.script.inc>
#include <meta_framework/meta_framework.script.inc>
        hooks = ProxyHooks{
            &registry,
            [](const Type &type) {
                return type.GetName() == "Engine::AssetRef" || type.GetName() == "Engine::ObjectHandle" || type.GetName() == "Engine::ComponentHandle";
            },
            [](ScriptCallContext *vm, Var &value) {
                const auto &name = value.GetType()->GetName();
                if (name == "Engine::ObjectHandle") PushGameObject(vm, value.Get<ObjectHandle>());
                else if (name == "Engine::ComponentHandle") PushComponent(vm, value.Get<ComponentHandle>());
                else if (name == "Engine::AssetRef") vm->PushString(value.Get<AssetRef>().GetGUID().string().c_str());
                else return false;
                return true;
            },
            [](ScriptCallContext *vm, int slot, Var &value) {
                if (value.GetType()->GetName() == "Engine::AssetRef") {
                    if (vm->Type(slot) != ScriptCallContext::Kind::String) {
                        vm->PushString("expected asset GUID");
                        return false;
                    }
                    value.Set<AssetRef>(AssetRef{GUID{std::string(vm->String(slot))}});
                    return true;
                }
                if (value.GetType()->GetName() == "Engine::ObjectHandle")
                    return WriteHandle<ObjectHandle>(vm, slot, value, [](const ScriptObjectRef &ref) {
                        auto *id = std::any_cast<ObjectHandle>(&ref.identity);
                        return id ? *id : ObjectHandle{};
                    });
                return WriteHandle<ComponentHandle>(vm, slot, value, [](const ScriptObjectRef &ref) {
                    auto *id = std::any_cast<ComponentHandle>(&ref.identity);
                    return id ? *id : ComponentHandle{};
                });
            },
            [](ScriptCallContext *vm) {
                if (auto *host = ScriptEnvironment::FromState(vm)) host->IncrementProxyCrossingCount();
            }
        };
        InitializeProxy(L, &hooks);
    }
} // namespace Engine::ScriptBridge
