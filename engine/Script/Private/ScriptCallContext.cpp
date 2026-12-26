#include "ContextAccess.h"
#include "lualib.h"
#include <cstdarg>
namespace Engine {
    namespace {
        struct alignas(double) Header {
            void (*release)(void *);
        };
    } // namespace
    bool ScriptCallContext::SameVM(const ScriptCallContext &other) const noexcept {
        return lua_mainthread(static_cast<lua_State *>(m_state))
               == lua_mainthread(static_cast<lua_State *>(other.m_state));
    }
    ScriptCallContext::Kind ScriptCallContext::Type(int index) {
        switch (lua_type(ContextAccess::State(this), index)) {
        case LUA_TNIL:
            return Kind::Nil;
        case LUA_TBOOLEAN:
            return Kind::Boolean;
        case LUA_TNUMBER:
            return Kind::Number;
        case LUA_TSTRING:
            return Kind::String;
        case LUA_TVECTOR:
            return Kind::Vector;
        default:
            return Kind::Other;
        }
    }
    void ScriptCallContext::PushCallback(Callback callback, const char *name, int captures) {
        auto *vm = ContextAccess::State(this);
        *static_cast<Callback *>(lua_newuserdata(vm, sizeof(Callback))) = callback;
        if (captures) lua_insert(vm, -captures - 1);
        lua_pushcclosure(
            vm,
            [](lua_State *state) -> int {
                auto frame = ContextAccess::Frame(state);
                return (*static_cast<Callback *>(lua_touserdata(state, lua_upvalueindex(1))))(&frame);
            },
            name,
            captures + 1
        );
    }
    int ScriptCallContext::Capture(int slot) {
        return lua_upvalueindex(slot + 1);
    }
    void *&ScriptCallContext::Host() {
        return lua_callbacks(ContextAccess::State(this))->userdata;
    }
    std::string ScriptCallContext::Caller() {
        lua_Debug debug{};
        if (lua_getinfo(ContextAccess::State(this), 1, "s", &debug) && debug.source) return debug.source;
        return {};
    }
    void ScriptCallContext::Traceback(const char *message, int level) {
        auto *vm = ContextAccess::State(this);
        luaL_traceback(vm, vm, message, level);
    }
    void ScriptCallContext::Format(const char *format, ...) {
        va_list args;
        va_start(args, format);
        lua_pushvfstring(ContextAccess::State(this), format, args);
        va_end(args);
    }
    void ScriptCallContext::Fail(const char *format, ...) {
        va_list args;
        va_start(args, format);
        lua_pushvfstring(ContextAccess::State(this), format, args);
        va_end(args);
        lua_error(ContextAccess::State(this));
    }
    void *ScriptCallContext::Allocate(size_t size, void (*destroy)(void *)) {

        auto *header = static_cast<Header *>(
            lua_newuserdatadtor(ContextAccess::State(this), sizeof(Header) + size, [](lua_State *, void *ptr) {
                auto *h = static_cast<Header *>(ptr);
                h->release(h + 1);
            })
        );
        header->release = destroy;
        return header + 1;
    }
    int ScriptCallContext::Top() {
        return lua_gettop(ContextAccess::State(this));
    }
    void ScriptCallContext::Restore(int a) {
        lua_settop(ContextAccess::State(this), a);
    }
    bool ScriptCallContext::IsNil(int a) {
        return lua_isnil(ContextAccess::State(this), a);
    }
    bool ScriptCallContext::IsNumber(int a) {
        return lua_isnumber(ContextAccess::State(this), a);
    }
    bool ScriptCallContext::IsBoolean(int a) {
        return lua_isboolean(ContextAccess::State(this), a);
    }
    bool ScriptCallContext::IsTable(int a) {
        return lua_istable(ContextAccess::State(this), a);
    }
    bool ScriptCallContext::IsVector(int a) {
        return lua_isvector(ContextAccess::State(this), a);
    }
    bool ScriptCallContext::IsString(int a) {
        return lua_isstring(ContextAccess::State(this), a);
    }
    bool ScriptCallContext::IsFunction(int a) {
        return lua_isfunction(ContextAccess::State(this), a);
    }
    bool ScriptCallContext::Boolean(int a) {
        return lua_toboolean(ContextAccess::State(this), a);
    }
    double ScriptCallContext::Number(int a) {
        return lua_tonumber(ContextAccess::State(this), a);
    }
    const char *ScriptCallContext::String(int a) {
        return lua_tostring(ContextAccess::State(this), a);
    }
    const char *ScriptCallContext::Bytes(int a, size_t *b) {
        return lua_tolstring(ContextAccess::State(this), a, b);
    }
    const float *ScriptCallContext::Vector(int a) {
        return lua_tovector(ContextAccess::State(this), a);
    }
    void *ScriptCallContext::Data(int a) {
        return static_cast<Header *>(lua_touserdata(ContextAccess::State(this), a)) + 1;
    }
    void ScriptCallContext::PushBoolean(bool a) {
        lua_pushboolean(ContextAccess::State(this), a);
    }
    void ScriptCallContext::PushNumber(double a) {
        lua_pushnumber(ContextAccess::State(this), a);
    }
    void ScriptCallContext::PushString(const char *a) {
        lua_pushstring(ContextAccess::State(this), a);
    }
    void ScriptCallContext::PushBytes(const char *a, size_t b) {
        lua_pushlstring(ContextAccess::State(this), a, b);
    }
    void ScriptCallContext::PushVector(float a, float b, float c) {
        lua_pushvector(ContextAccess::State(this), a, b, c);
    }
    void ScriptCallContext::PushNil() {
        lua_pushnil(ContextAccess::State(this));
    }
    void ScriptCallContext::Copy(int a) {
        lua_pushvalue(ContextAccess::State(this), a);
    }
    void ScriptCallContext::Insert(int a) {
        lua_insert(ContextAccess::State(this), a);
    }
    void ScriptCallContext::Remove(int a) {
        lua_remove(ContextAccess::State(this), a);
    }
    void ScriptCallContext::Pop(int a) {
        lua_pop(ContextAccess::State(this), a);
    }
    bool ScriptCallContext::Next(int a) {
        return lua_next(ContextAccess::State(this), a);
    }
    void ScriptCallContext::ReadIndex(int a, int b) {
        lua_rawgeti(ContextAccess::State(this), a, b);
    }
    void ScriptCallContext::WriteIndex(int a, int b) {
        lua_rawseti(ContextAccess::State(this), a, b);
    }
    bool ScriptCallContext::Same(int a, int b) {
        return lua_rawequal(ContextAccess::State(this), a, b);
    }
    int ScriptCallContext::Length(int a) {
        return lua_objlen(ContextAccess::State(this), a);
    }
    void ScriptCallContext::PushReference(int a) {
        lua_getref(ContextAccess::State(this), a);
    }
    int ScriptCallContext::Reference(int a) {
        return lua_ref(ContextAccess::State(this), a);
    }
    void ScriptCallContext::Release(int a) {
        lua_unref(ContextAccess::State(this), a);
    }
    void ScriptCallContext::ReadField(int a, const char *b) {
        lua_getfield(ContextAccess::State(this), a, b);
    }
    void ScriptCallContext::WriteField(int a, const char *b) {
        lua_setfield(ContextAccess::State(this), a, b);
    }
    void ScriptCallContext::DefineGlobal(const char *a) {
        lua_setglobal(ContextAccess::State(this), a);
    }
    void ScriptCallContext::ReadKey(int a) {
        lua_gettable(ContextAccess::State(this), a);
    }
    void ScriptCallContext::SetMetatable(int a) {
        lua_setmetatable(ContextAccess::State(this), a);
    }
    void ScriptCallContext::NewTable() {
        lua_newtable(ContextAccess::State(this));
    }
    void ScriptCallContext::CreateTable(int a, int b) {
        lua_createtable(ContextAccess::State(this), a, b);
    }
    int ScriptCallContext::ProtectedCall(int a, int b, int c) {
        return lua_pcall(ContextAccess::State(this), a, b, c);
    }
    double ScriptCallContext::RequireNumber(int a) {
        return luaL_checknumber(ContextAccess::State(this), a);
    }
    const char *ScriptCallContext::RequireString(int a) {
        return luaL_checkstring(ContextAccess::State(this), a);
    }
    double ScriptCallContext::OptionalNumber(int a, double b) {
        return luaL_optnumber(ContextAccess::State(this), a, b);
    }
} // namespace Engine
