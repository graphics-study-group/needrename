#ifndef SCRIPT_SCRIPTBRIDGE_INCLUDED
#define SCRIPT_SCRIPTBRIDGE_INCLUDED

// Internal to the Script module: the reflection proxy and the value marshalling
// between the reflection registry and the VM. Nothing here is part of the engine's
// public surface.

#include "ScriptValue.h"
#include <Script/ReflectionBridge.h>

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
    /// @brief Push a proxy for an engine object; pushes nil for a dead handle.
    void PushGameObject(lua_State *L, ObjectHandle handle);
    void PushComponent(lua_State *L, ComponentHandle handle);

    /// @brief Install Framework handle conversion for this VM.
    void BindHandles(lua_State *L);
    /// @brief Push a property value.
    void PushPropertyValue(lua_State *L, const ScriptPropertyValue &value);
    /// @brief Read a property value of the given kind, coercing the Lua value.
    bool ReadPropertyValue(lua_State *L, int index, ScriptPropertyValue::Kind kind, ScriptPropertyValue &out);

    /// @brief Push a call-site value.
    void PushScriptValue(lua_State *L, const ScriptValue &value);
    /// @brief Read a call-site value.
    bool ReadScriptValue(lua_State *L, int index, ScriptValue &out);

} // namespace Engine::ScriptBridge

#endif // SCRIPT_SCRIPTBRIDGE_INCLUDED
