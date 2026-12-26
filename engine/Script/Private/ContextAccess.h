#pragma once
#include "lua.h"
#include <Script/Binding/ScriptCallContext.h>
namespace Engine {
    struct ContextAccess {
        static ScriptCallContext Frame(lua_State *state) {
            return ScriptCallContext(state);
        }
        static lua_State *State(ScriptCallContext *context) {
            return static_cast<lua_State *>(context->m_state);
        }
    };
} // namespace Engine
