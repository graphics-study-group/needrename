#ifndef SCRIPT_SCRIPTBRIDGE_INCLUDED
#define SCRIPT_SCRIPTBRIDGE_INCLUDED

#include "ScriptValue.h"
#include <Script/ReflectionBridge.h>

#include <AnnoRefl/Var.h>
#include <Framework/World/Handle.h>

#include <memory>
#include <string>
#include <utility>

#include <Script/Binding/ScriptCallContext.h>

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
    void PushGameObject(ScriptCallContext *L, ObjectHandle handle);

    /**
     * @brief Push a component proxy or nil for an expired handle.
     *
     * @param L Host VM.
     * @param handle Scene component handle.
     */
    void PushComponent(ScriptCallContext *L, ComponentHandle handle);

    /**
     * @brief Register Framework handle conversions.
     *
     * @param L Host VM.
     */
    void BindHandles(ScriptCallContext *L, ProxyHooks &hooks, ScriptBindingRegistry &registry);

    /**
     * @brief Push a property onto the Luau stack.
     *
     * @param L Host VM.
     * @param value Source value.
     */
    void PushPropertyValue(ScriptCallContext *L, const ScriptPropertyValue &value);

    /**
     * @brief Read a property from the Luau stack.
     *
     * @param L Host VM.
     * @param index Stack position.
     * @param kind Declared property kind.
     * @param out Converted value.
     * @return True on success. Failure pushes a diagnostic.
     */
    bool ReadPropertyValue(ScriptCallContext *L, int index, ScriptPropertyValue::Kind kind, ScriptPropertyValue &out);

    /**
     * @brief Push a method argument onto the Luau stack.
     *
     * @param L Host VM.
     * @param value Source value.
     */
    void PushScriptValue(ScriptCallContext *L, const ScriptValue &value);

    /**
     * @brief Read a method argument from the Luau stack.
     *
     * @param L Host VM.
     * @param index Stack position.
     * @param out Converted value.
     * @return True on success. Failure pushes a diagnostic.
     */
    bool ReadScriptValue(ScriptCallContext *L, int index, ScriptValue &out);

} // namespace Engine::ScriptBridge

#endif // SCRIPT_SCRIPTBRIDGE_INCLUDED
