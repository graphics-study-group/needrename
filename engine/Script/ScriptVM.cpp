#include "Private/ReflectionNative.h"
#include "ScriptVM.h"
#include "ReflectionBridge.h"
#include "lua.h"
#include "luacode.h"
#include "lualib.h"
#include <AnnoRefl/Type.h>
#include <cstdlib>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
namespace Engine {
    /** @brief Validate a Luau chunk in an isolated VM. */
    bool CompileScriptSource(const std::string &source, const std::string &chunk_name, std::string &error) {
        lua_State *L = luaL_newstate();
        if (L == nullptr) {
            error = "cannot create a Luau state";
            return false;
        }
        size_t bytecode_size = 0;
        char *bytecode = luau_compile(source.data(), source.size(), nullptr, &bytecode_size);
        if (bytecode == nullptr || bytecode_size == 0) {
            std::free(bytecode);
            lua_close(L);
            error = "the compiler rejected the source";
            return false;
        }
        const int status = luau_load(L, chunk_name.c_str(), bytecode, bytecode_size, 0);
        std::free(bytecode);
        if (status != 0) {
            const char *message = lua_tostring(L, -1);
            error = message != nullptr ? message : "loading the chunk failed";
            lua_close(L);
            return false;
        }
        lua_close(L);
        return true;
    }

    namespace {
        /** @brief Preserve the caller's stack across a host operation. */
        struct Stack {
            lua_State *vm;
            int top;

            /** @brief Capture the current stack depth. */
            explicit Stack(lua_State *state) : vm(state), top(lua_gettop(state)) {
            }

            /** @brief Restore the caller's stack depth. */
            ~Stack() {
                lua_settop(vm, top);
            }
        };

        /** @brief Push a host scalar or nil onto the Luau stack. */
        void Push(lua_State *vm, const ScriptVM::Value &value) {
            if (auto number = std::get_if<double>(&value)) lua_pushnumber(vm, *number);
            else if (auto flag = std::get_if<bool>(&value)) lua_pushboolean(vm, *flag);
            else if (auto text = std::get_if<std::string>(&value)) lua_pushlstring(vm, text->data(), text->size());
            else lua_pushnil(vm);
        }

        /** @brief Convert a Luau result to a host scalar or an empty value. */
        ScriptVM::Value Read(lua_State *vm, int index) {
            switch (lua_type(vm, index)) {
            case LUA_TNUMBER:
                return lua_tonumber(vm, index);
            case LUA_TBOOLEAN:
                return bool(lua_toboolean(vm, index));
            case LUA_TSTRING: {
                size_t length;
                auto text = lua_tolstring(vm, index, &length);
                return std::string(text, length);
            }
            case LUA_TNIL:
                return {};
            default:
                throw std::runtime_error("Unsupported script value");
            }
        }
    } // namespace

    /** @brief Own the Luau VM, host bindings, module cache and live instance references. */
    struct ScriptVM::Impl {
        lua_State *vm = luaL_newstate();
        ScriptCallContext context = ContextAccess::Frame(vm);
        bool sealed{};
        std::string error;
        Resolver resolver;
        std::unordered_map<std::string, Function> functions;
        std::unordered_map<std::string, std::string> sources;
        std::unordered_map<std::string, int> modules;
        std::unordered_map<int, std::string> names;
        std::unordered_set<std::string> loading;
        std::unordered_set<int> instances;

        /** @brief Close the VM and release its script objects. */
        ~Impl() {
            if (vm) lua_close(vm);
        }

        /** @brief Enforce the binding phase for changes to globals. */
        void CheckOpen() {
            if (sealed) throw std::logic_error("Script globals are sealed");
        }

        /** @brief Compile source and push the executable chunk onto the target stack. */
        bool PushChunk(lua_State *state, const std::string &name, const std::string &source) {
            size_t size = 0;
            std::unique_ptr<char, decltype(&std::free)> code(
                luau_compile(source.data(), source.size(), nullptr, &size), std::free
            );
            if (!code) {
                error = name + " compilation failed";
                return false;
            }
            if (luau_load(state, name.c_str(), code.get(), size, 0)) {
                const char *message = lua_tostring(state, -1);
                error = name + " " + (message ? message : "compilation error");
                lua_pop(state, 1);
                return false;
            }
            return true;
        }

        /** @brief Cache each module by name and detect circular imports. */
        int Load(lua_State *state, const std::string &name, const std::string &source) {
            if (auto it = modules.find(name); it != modules.end()) return it->second;
            if (!loading.insert(name).second) {
                error = "Circular require " + name;
                return 0;
            }

            /** @brief Track the current module for the duration of its load. */
            struct Guard {
                Impl &owner;
                const std::string &name;

                /** @brief Mark the module load as complete on every exit. */
                ~Guard() {
                    owner.loading.erase(name);
                }
            } guard{*this, name};
            Stack stack(state);
            if (!PushChunk(state, name, source)) return 0;
            if (lua_pcall(state, 0, 1, 0)) {
                const char *message = lua_tostring(state, -1);
                error = name + " " + (message ? message : "module error");
                return 0;
            }
            if (!lua_istable(state, -1)) {
                error = name + " must return a table";
                return 0;
            }
            int ref = lua_ref(state, -1);
            modules.emplace(name, ref);
            names.emplace(ref, name);
            return ref;
        }

        /** @brief Resolve imports through preloaded sources and the host resolver. */
        static int Require(lua_State *L) {
            auto &self = *static_cast<Impl *>(lua_touserdata(L, lua_upvalueindex(1)));
            const char *path = luaL_checkstring(L, 1);
            int ref = 0;
            try {
                if (auto it = self.modules.find(path); it != self.modules.end()) ref = it->second;
                else if (auto source = self.sources.find(path); source != self.sources.end())
                    ref = self.Load(L, path, source->second);
                else if (self.resolver) ref = self.Load(L, path, self.resolver(path));
                else self.error = std::string("Unknown module ") + path;
            } catch (const std::exception &ex) {
                self.error = ex.what();
            }
            if (!ref) luaL_errorL(L, "%s", self.error.c_str());
            lua_getref(L, ref);
            return 1;
        }

        /** @brief Dispatch a host function and translate exceptions into Luau errors. */
        static int Invoke(lua_State *L) {
            auto &function = *static_cast<Function *>(lua_touserdata(L, lua_upvalueindex(1)));
            try {
                Arguments args;
                for (int i = 1; i <= lua_gettop(L); ++i) args.push_back(Read(L, i));
                Push(L, function(args));
                return 1;
            } catch (const std::exception &ex) {
                lua_pushstring(L, ex.what());
            }
            lua_error(L);
        }
    };

    /** @brief Initialize the VM with selected libraries and module loading. */
    ScriptVM::ScriptVM() : m_impl(std::make_unique<Impl>()) {
        auto L = m_impl->vm;
        if (!L) throw std::bad_alloc();
        auto open = [L](lua_CFunction fn, const char *name) {
            lua_pushcfunction(L, fn, name);
            lua_pushstring(L, name);
            lua_call(L, 1, 0);
        };
        open(luaopen_base, "");
        open(luaopen_coroutine, LUA_COLIBNAME);
        open(luaopen_table, LUA_TABLIBNAME);
        open(luaopen_string, LUA_STRLIBNAME);
        open(luaopen_bit32, LUA_BITLIBNAME);
        open(luaopen_math, LUA_MATHLIBNAME);
        open(luaopen_utf8, LUA_UTF8LIBNAME);
        open(luaopen_vector, LUA_VECLIBNAME);
        lua_pushlightuserdata(L, m_impl.get());
        lua_pushcclosure(L, Impl::Require, "require", 1);
        lua_setglobal(L, "require");
    }

    /** @brief Release the script system and its VM. */
    ScriptVM::~ScriptVM() = default;

    /** @brief Provide direct VM access for host bindings. */
    ScriptCallContext *ScriptVM::Context() const noexcept {
        return &m_impl->context;
    }

    /** @brief Freeze global bindings while keeping host objects live. */
    void ScriptVM::Seal() {
        if (!m_impl->sealed) {
            luaL_sandbox(m_impl->vm);
            lua_setsafeenv(m_impl->vm, LUA_GLOBALSINDEX, false);
            m_impl->sealed = true;
        }
    }

    /** @brief Expose a host function to scripts. */
    void ScriptVM::Bind(std::string name, Function function) {
        m_impl->CheckOpen();
        auto L = m_impl->vm;
        auto [it, ok] = m_impl->functions.emplace(name, std::move(function));
        if (!ok) throw std::logic_error("Duplicate script binding");
        lua_pushlightuserdata(L, &it->second);
        lua_pushcclosure(L, Impl::Invoke, it->first.c_str(), 1);
        lua_setglobal(L, name.c_str());
    }

    /** @brief Bind a global proxy that resolves its target on access. */
    void ScriptVM::BindObject(
        const std::string &name, std::shared_ptr<const AnnoRefl::Type> type, std::function<void *()> resolve
    ) {
        m_impl->CheckOpen();
        if (!type || !resolve) throw std::invalid_argument("Missing reflected type or resolver");
        ScriptBridge::ScriptObjectRef ref;
        ref.resolve = [type, resolve = std::move(resolve)]() {
            return ScriptBridge::ScriptObjectRef::Target{type, resolve()};
        };
        ScriptBridge::PushObject(m_impl->vm, std::move(ref), type->GetName());
        lua_setglobal(m_impl->vm, name.c_str());
    }

    /** @brief Register source for a named import. */
    void ScriptVM::Preload(std::string name, std::string source) {
        m_impl->CheckOpen();
        m_impl->sources[std::move(name)] = std::move(source);
    }

    /** @brief Set the host lookup for module sources. */
    void ScriptVM::SetResolver(Resolver resolver) {
        m_impl->CheckOpen();
        m_impl->resolver = std::move(resolver);
    }

    /** @brief Prepare a chunk for execution on the VM stack. */
    bool ScriptVM::PushChunk(const std::string &name, const std::string &source) {
        return m_impl->PushChunk(m_impl->vm, name, source);
    }

    /** @brief Seal globals and load a named module. */
    int ScriptVM::Load(const std::string &name, const std::string &source) {
        Seal();
        return m_impl->Load(m_impl->vm, name, source);
    }

    /** @brief Create an instance that inherits from the module table. */
    int ScriptVM::Instantiate(int module) {
        auto L = m_impl->vm;
        Stack stack(L);
        if (!m_impl->names.contains(module) || m_impl->instances.contains(module)) return 0;
        lua_newtable(L);
        lua_newtable(L);
        lua_getref(L, module);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, -2);
        int ref = lua_ref(L, -1);
        m_impl->instances.insert(ref);
        m_impl->names.emplace(ref, m_impl->names.at(module));
        return ref;
    }

    /** @brief Release the VM reference to a script instance. */
    void ScriptVM::Release(int instance) {
        if (m_impl->instances.erase(instance)) {
            m_impl->names.erase(instance);
            lua_unref(m_impl->vm, instance);
        }
    }

    /** @brief Return the latest script diagnostic. */
    const std::string &ScriptVM::LastError() const {
        return m_impl->error;
    }

    /** @brief Call a module function or an instance method with host values. */
    bool ScriptVM::Call(int target, const std::string &method, const Arguments &args, Value &result) {
        auto L = m_impl->vm;
        Stack stack(L);
        auto &impl = *m_impl;
        if (!impl.names.contains(target)) {
            impl.error = "Invalid target";
            return false;
        }
        auto prefix = impl.names.at(target) + "." + method + " ";
        bool instance = impl.instances.contains(target);
        lua_getref(L, target);
        lua_getfield(L, -1, method.c_str());
        if (!lua_isfunction(L, -1)) {
            impl.error = prefix + "missing function";
            return false;
        }
        if (!lua_checkstack(L, int(args.size()) + 2)) {
            impl.error = prefix + "stack overflow";
            return false;
        }
        if (instance) lua_pushvalue(L, -2);
        for (auto &arg : args) Push(L, arg);
        if (lua_pcall(L, int(args.size()) + instance, 1, 0)) {
            auto message = lua_tostring(L, -1);
            impl.error = prefix + (message ? message : "call failed");
            return false;
        }
        try {
            result = Read(L, -1);
            return true;
        } catch (const std::exception &ex) {
            impl.error = prefix + ex.what();
            return false;
        }
    }
} // namespace Engine
