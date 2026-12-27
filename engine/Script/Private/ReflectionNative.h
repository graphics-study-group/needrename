#pragma once
#include "../ReflectionBridge.h"
#include "ContextAccess.h"
namespace Engine::ScriptBridge {
    void InitializeProxy(lua_State *, const ProxyHooks *hooks = nullptr);
    void PushObject(lua_State *, ScriptObjectRef, const std::string &);
    ScriptObjectRef *GetRef(lua_State *, int);
    std::string DescribeLuaValue(lua_State *, int);
    /**
     * @brief Push a borrowed reference tied to the root object.
     *
     * @param L Host VM.
     * @param origin Root proxy.
     * @param var Reference result.
     */
    void PushPinnedValue(lua_State *L, const ScriptObjectRef &origin, AnnoRefl::Var var);

    /**
     * @brief Push a reflected value onto the Luau stack.
     *
     * @param L Host VM.
     * @param var Source value.
     */
    void PushVar(lua_State *L, AnnoRefl::Var &var);

    /**
     * @brief Convert a Luau value to the target type.
     *
     * @param L Host VM.
     * @param index Stack position.
     * @param target Typed destination.
     * @return True on success. Failure pushes a diagnostic.
     */
    bool ReadVar(lua_State *L, int index, AnnoRefl::Var &target);

} // namespace Engine::ScriptBridge
