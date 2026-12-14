#ifndef SCRIPT_REFLECTIONBRIDGE_INCLUDED
#define SCRIPT_REFLECTIONBRIDGE_INCLUDED

// Internal to the Script module: the reflection proxy and the value marshalling
// between the reflection registry and the VM. Nothing here is part of the engine's
// public surface.

#include "script_export.h"
#include <any>
#include <functional>

#include <AnnoRefl/Var.h>

#include <memory>
#include <string>
#include <utility>

struct lua_State;

namespace AnnoRefl {
    class Type;
}

namespace Engine::ScriptBridge {
    /// @brief Host conversions and instrumentation installed per VM.
    struct ProxyHooks {
        bool (*handles)(const AnnoRefl::Type &);
        bool (*push)(lua_State *, AnnoRefl::Var &);
        bool (*read)(lua_State *, int, AnnoRefl::Var &);
        void (*crossing)(lua_State *);
    };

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
        using Target = std::pair<std::shared_ptr<const AnnoRefl::Type>, void *>;
        std::function<Target()> resolve;
        std::any identity;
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
    SCRIPT_API void InitializeProxy(lua_State *L, const ProxyHooks *hooks = nullptr);
    /// @brief Publish a dynamically resolved object on the stack.
    SCRIPT_API void PushObject(lua_State *L, ScriptObjectRef ref, const std::string &name);
    /// @brief Inspect the identity of a live proxy.
    SCRIPT_API ScriptObjectRef *GetRef(lua_State *L, int index);

    /// @brief Push a proxy for a value borrowed from `origin` (a reference result).
    void PushPinnedValue(lua_State *L, const ScriptObjectRef &origin, AnnoRefl::Var var);

    /// @brief Push a reflected value as a Lua value (proxy, vector, string, number or nil).
    void PushVar(lua_State *L, AnnoRefl::Var &var);
    /// @brief Read the Lua value at `index` into an existing Var, coercing by its type.
    /// @return False with an error string pushed when the value does not fit.
    bool ReadVar(lua_State *L, int index, AnnoRefl::Var &target);

    /// @brief Describe a Lua value's type for error messages ("number", "table", ...).
    SCRIPT_API std::string DescribeLuaValue(lua_State *L, int index);
} // namespace Engine::ScriptBridge

#endif // SCRIPT_REFLECTIONBRIDGE_INCLUDED
