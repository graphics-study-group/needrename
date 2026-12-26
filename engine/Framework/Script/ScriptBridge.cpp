#include "ScriptBridge.h"

#include "ScriptSystem.h"

#include <AnnoRefl/reflection.h>
#include <Framework/Component/Component.h>
#include <Framework/Object/GameObject.h>
#include <Framework/World/Scene.h>

#include <SDL3/SDL.h>

#include "lua.h"
#include "lualib.h"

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
        bool WriteHandle(lua_State *L, int index, Var &target, TGetter getter) {
            if (lua_isnil(L, index)) {
                target.Set<THandle>(THandle{});
                return true;
            }
            auto *ref = GetRef(L, index);
            if (ref == nullptr) {
                lua_pushfstring(
                    L,
                    "expected an engine object for %s, got %s",
                    target.GetType()->GetName().c_str(),
                    DescribeLuaValue(L, index).c_str()
                );
                return false;
            }
            const THandle handle = getter(*ref);
            if (!handle.IsValid()) {
                lua_pushfstring(
                    L, "the engine object passed for %s refers to a different kind", target.GetType()->GetName().c_str()
                );
                return false;
            }
            target.Set<THandle>(handle);
            return true;
        }
    } // namespace

    /** @brief Push a typed component property into Luau. */
    void PushPropertyValue(lua_State *L, const ScriptPropertyValue &value) {
        switch (value.kind) {
        case ScriptPropertyValue::Kind::Number:
            lua_pushnumber(L, value.number);
            return;
        case ScriptPropertyValue::Kind::String:
        case ScriptPropertyValue::Kind::Enum:
            lua_pushlstring(L, value.text.data(), value.text.size());
            return;
        case ScriptPropertyValue::Kind::Bool:
            lua_pushboolean(L, value.boolean ? 1 : 0);
            return;
        case ScriptPropertyValue::Kind::Vector:
            lua_pushvector(L, value.vector.x, value.vector.y, value.vector.z);
            return;
        case ScriptPropertyValue::Kind::Asset:
            lua_pushstring(L, value.asset.string().c_str());
            return;
        case ScriptPropertyValue::Kind::ObjectHandle:
            PushGameObject(L, value.object);
            return;
        case ScriptPropertyValue::Kind::ComponentHandle:
            PushComponent(L, value.component);
            return;
        case ScriptPropertyValue::Kind::None:
        default:
            lua_pushnil(L);
            return;
        }
    }

    /** @brief Read a script value according to its declared property kind. */
    bool ReadPropertyValue(lua_State *L, int index, ScriptPropertyValue::Kind kind, ScriptPropertyValue &out) {
        // A nil default represents an empty scene or asset reference.
        if (lua_isnil(L, index)) {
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
            if (!lua_isnumber(L, index)) {
                lua_pushfstring(L, "expected number, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeNumber(lua_tonumber(L, index));
            return true;
        case ScriptPropertyValue::Kind::String: {
            size_t length = 0;
            const char *text = lua_tolstring(L, index, &length);
            if (text == nullptr) {
                lua_pushfstring(L, "expected string, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeString(std::string{text, length});
            return true;
        }
        case ScriptPropertyValue::Kind::Enum: {
            size_t length = 0;
            const char *text = lua_tolstring(L, index, &length);
            if (text == nullptr) {
                lua_pushfstring(L, "expected an enum value name, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeEnum(std::string{text, length});
            return true;
        }
        case ScriptPropertyValue::Kind::Bool:
            if (!lua_isboolean(L, index)) {
                lua_pushfstring(L, "expected boolean, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeBool(lua_toboolean(L, index) != 0);
            return true;
        case ScriptPropertyValue::Kind::Vector:
            if (!lua_isvector(L, index)) {
                lua_pushfstring(L, "expected vector, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeVector(
                glm::vec3{lua_tovector(L, index)[0], lua_tovector(L, index)[1], lua_tovector(L, index)[2]}
            );
            return true;
        case ScriptPropertyValue::Kind::Asset: {
            size_t length = 0;
            const char *text = lua_tolstring(L, index, &length);
            if (text == nullptr) {
                lua_pushfstring(L, "expected an asset GUID, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeAsset(GUID{std::string{text, length}});
            return true;
        }
        case ScriptPropertyValue::Kind::ObjectHandle: {
            auto *ref = GetRef(L, index);
            if (ref == nullptr || !std::any_cast<ObjectHandle>(&ref->identity)) {
                lua_pushfstring(L, "expected a game object, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeObjectHandle(std::any_cast<ObjectHandle>(ref->identity));
            return true;
        }
        case ScriptPropertyValue::Kind::ComponentHandle: {
            auto *ref = GetRef(L, index);
            if (ref == nullptr || !std::any_cast<ComponentHandle>(&ref->identity)) {
                lua_pushfstring(L, "expected a component, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeComponentHandle(std::any_cast<ComponentHandle>(ref->identity));
            return true;
        }
        case ScriptPropertyValue::Kind::None:
        default:
            lua_pushliteral(L, "unsupported property kind");
            return false;
        }
    }

    /** @brief Push a callback value onto the Luau stack. */
    void PushScriptValue(lua_State *L, const ScriptValue &value) {
        switch (value.kind) {
        case ScriptValue::Kind::Bool:
            lua_pushboolean(L, value.boolean ? 1 : 0);
            return;
        case ScriptValue::Kind::Number:
            lua_pushnumber(L, value.number);
            return;
        case ScriptValue::Kind::String:
            lua_pushlstring(L, value.text.data(), value.text.size());
            return;
        case ScriptValue::Kind::Vector:
            lua_pushvector(L, value.vector.x, value.vector.y, value.vector.z);
            return;
        case ScriptValue::Kind::None:
        default:
            lua_pushnil(L);
            return;
        }
    }

    /** @brief Convert a Luau callback result to a host value. */
    bool ReadScriptValue(lua_State *L, int index, ScriptValue &out) {
        switch (lua_type(L, index)) {
        case LUA_TBOOLEAN:
            out = ScriptValue::MakeBool(lua_toboolean(L, index) != 0);
            return true;
        case LUA_TNUMBER:
            out = ScriptValue::MakeNumber(lua_tonumber(L, index));
            return true;
        case LUA_TSTRING: {
            size_t length = 0;
            const char *text = lua_tolstring(L, index, &length);
            out = ScriptValue::MakeString(std::string{text, length});
            return true;
        }
        case LUA_TVECTOR:
            out = ScriptValue::MakeVector(
                glm::vec3{lua_tovector(L, index)[0], lua_tovector(L, index)[1], lua_tovector(L, index)[2]}
            );
            return true;
        case LUA_TNIL:
            out = ScriptValue{};
            return true;
        default:
            lua_pushfstring(L, "unsupported argument type %s", DescribeLuaValue(L, index).c_str());
            return false;
        }
    }

    /** @brief Expose a game object through its scene handle. */
    void PushGameObject(lua_State *L, ObjectHandle handle) {
        if (!handle.IsValid() || handle.GetGameObject() == nullptr) {
            lua_pushnil(L);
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
    void PushComponent(lua_State *L, ComponentHandle handle) {
        if (!handle.IsValid() || handle.GetComponent() == nullptr) {
            lua_pushnil(L);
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
    void BindHandles(lua_State *L) {
        static const ProxyHooks hooks{
            [](const Type &type) {
                return type.GetName() == "Engine::AssetRef" || type.GetName() == "Engine::ObjectHandle" || type.GetName() == "Engine::ComponentHandle";
            },
            [](lua_State *vm, Var &value) {
                const auto &name = value.GetType()->GetName();
                if (name == "Engine::ObjectHandle") PushGameObject(vm, value.Get<ObjectHandle>());
                else if (name == "Engine::ComponentHandle") PushComponent(vm, value.Get<ComponentHandle>());
                else if (name == "Engine::AssetRef") lua_pushstring(vm, value.Get<AssetRef>().GetGUID().string().c_str());
                else return false;
                return true;
            },
            [](lua_State *vm, int slot, Var &value) {
                if (value.GetType()->GetName() == "Engine::AssetRef") {
                    if (lua_type(vm, slot) != LUA_TSTRING) {
                        lua_pushstring(vm, "expected asset GUID");
                        return false;
                    }
                    value.Set<AssetRef>(AssetRef{GUID{std::string(lua_tostring(vm, slot))}});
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
            [](lua_State *vm) {
                if (auto *host = ScriptEnvironment::FromState(vm)) host->IncrementProxyCrossingCount();
            }
        };
        InitializeProxy(L, &hooks);
    }
} // namespace Engine::ScriptBridge
