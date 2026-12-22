#ifndef SCRIPT_SCRIPTBRIDGE_INCLUDED
#define SCRIPT_SCRIPTBRIDGE_INCLUDED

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
    /**
     * @brief Push a game object proxy or nil for an expired handle.
     *
     * @param L Host VM.
     * @param handle Scene game object handle.
     */
    void PushGameObject(lua_State *L, ObjectHandle handle);

    /**
     * @brief Push a component proxy or nil for an expired handle.
     *
     * @param L Host VM.
     * @param handle Scene component handle.
     */
    void PushComponent(lua_State *L, ComponentHandle handle);

    /**
     * @brief Register Framework handle conversions.
     *
     * @param L Host VM.
     */
    void BindHandles(lua_State *L);

    /**
     * @brief Push a property onto the Luau stack.
     *
     * @param L Host VM.
     * @param value Source value.
     */
    void PushPropertyValue(lua_State *L, const ScriptPropertyValue &value);

    /**
     * @brief Read a property from the Luau stack.
     *
     * @param L Host VM.
     * @param index Stack position.
     * @param kind Declared property kind.
     * @param out Converted value.
     * @return True on success. Failure pushes a diagnostic.
     */
    bool ReadPropertyValue(lua_State *L, int index, ScriptPropertyValue::Kind kind, ScriptPropertyValue &out);

    /**
     * @brief Push a method argument onto the Luau stack.
     *
     * @param L Host VM.
     * @param value Source value.
     */
    void PushScriptValue(lua_State *L, const ScriptValue &value);

    /**
     * @brief Read a method argument from the Luau stack.
     *
     * @param L Host VM.
     * @param index Stack position.
     * @param out Converted value.
     * @return True on success. Failure pushes a diagnostic.
     */
    bool ReadScriptValue(lua_State *L, int index, ScriptValue &out);

} // namespace Engine::ScriptBridge

#endif // SCRIPT_SCRIPTBRIDGE_INCLUDED
