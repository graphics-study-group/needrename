#pragma once
#include <Script/Binding/ScriptCallContext.h>
#include "lua.h"
namespace Engine {
    struct ContextAccess {
        static ScriptCallContext Frame(lua_State *state) { return ScriptCallContext(state); }
        static lua_State *State(ScriptCallContext *context) { return static_cast<lua_State *>(context->m_state); }
    };
}
