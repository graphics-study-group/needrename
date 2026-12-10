#ifndef SCRIPT_SCRIPTBRIDGE_INCLUDED
#define SCRIPT_SCRIPTBRIDGE_INCLUDED

// Internal to the Script module: the reflection proxy and the value marshalling
// between the reflection registry and the VM. Nothing here is part of the engine's
// public surface.

#include "ScriptValue.h"

#include <AnnoRefl/Var.h>
#include <Framework/World/Handle.h>

#include <memory>
#include <string>
#include <utility>

struct lua_State;

namespace AnnoRefl {
    class Type;
}

namespace Engine::ScriptBridge {
    /**
     * @brief What a script-side object proxy refers to.
     *
     * A proxy never holds a raw engine pointer that outlives the access: it holds the
     * root's handle and re-resolves it every time, so a destroyed object yields the
     * dead-object result instead of a dangling read. A value *inside* a root (a
     * member, a reference return) is reached through the root plus a relative path,
     * and a by-value return is owned by the proxy itself.
     */
    struct ScriptObjectRef {
        enum class RootKind : uint8_t {
            GameObject,
            Component,
            Value
        };

        RootKind root_kind{RootKind::GameObject};
        ObjectHandle object{};
        ComponentHandle component{};
        /// @brief Field path below the root value (empty means the root itself).
        std::string path{};
        /// @brief A by-value result this proxy owns (RootKind::Value only).
        AnnoRefl::Var owned_var{};
        /// @brief A borrowed value inside the root (RootKind::Value only).
        std::shared_ptr<const AnnoRefl::Type> pinned_type{};
        void *pinned_value{nullptr};

        /// @brief Resolve the current (type, address); (nullptr, nullptr) when dead.
        std::pair<std::shared_ptr<const AnnoRefl::Type>, void *> Resolve();
        bool IsDead();

        ScriptObjectRef() = default;
        ScriptObjectRef(ScriptObjectRef &&) noexcept = default;
        ScriptObjectRef &operator=(ScriptObjectRef &&) noexcept = default;
        ScriptObjectRef(const ScriptObjectRef &) = delete;
        ScriptObjectRef &operator=(const ScriptObjectRef &) = delete;

        /// @brief A proxy for the same root, one field deeper.
        ScriptObjectRef Child(const std::string &name) const;
    };

    /// @brief Create the proxy metatable cache in the VM's registry.
    void InitializeProxy(lua_State *L);
    /// @brief Release the C-side bookkeeping the proxy accumulated.
    void ShutdownProxy();

    /// @brief Push a proxy for an engine object; pushes nil for a dead handle.
    void PushGameObject(lua_State *L, ObjectHandle handle);
    void PushComponent(lua_State *L, ComponentHandle handle);

    /// @brief Push a proxy for a value borrowed from `origin` (a reference result).
    void PushPinnedValue(lua_State *L, const ScriptObjectRef &origin, AnnoRefl::Var var);

    /// @brief Push a reflected value as a Lua value (proxy, vector, string, number or nil).
    void PushVar(lua_State *L, AnnoRefl::Var &var);
    /// @brief Read the Lua value at `index` into an existing Var, coercing by its type.
    /// @return False with an error string pushed when the value does not fit.
    bool ReadVar(lua_State *L, int index, AnnoRefl::Var &target);

    /// @brief Push a property value.
    void PushPropertyValue(lua_State *L, const ScriptPropertyValue &value);
    /// @brief Read a property value of the given kind, coercing the Lua value.
    bool ReadPropertyValue(lua_State *L, int index, ScriptPropertyValue::Kind kind, ScriptPropertyValue &out);

    /// @brief Push a call-site value.
    void PushScriptValue(lua_State *L, const ScriptValue &value);
    /// @brief Read a call-site value.
    bool ReadScriptValue(lua_State *L, int index, ScriptValue &out);

    /// @brief Describe a Lua value's type for error messages ("number", "table", ...).
    std::string DescribeLuaValue(lua_State *L, int index);
} // namespace Engine::ScriptBridge

#endif // SCRIPT_SCRIPTBRIDGE_INCLUDED
