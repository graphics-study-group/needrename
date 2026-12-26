#ifndef SCRIPT_REFLECTIONBRIDGE_INCLUDED
#define SCRIPT_REFLECTIONBRIDGE_INCLUDED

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
    /** @brief Per-VM hooks for host types and proxy access tracking. */
    struct ProxyHooks {
        bool (*handles)(const AnnoRefl::Type &);
        bool (*push)(lua_State *, AnnoRefl::Var &);
        bool (*read)(lua_State *, int, AnnoRefl::Var &);
        void (*crossing)(lua_State *);
    };

    /** @brief Resolves a reflected object or a borrowed member through its host. */
    struct ScriptObjectRef {
        using Target = std::pair<std::shared_ptr<const AnnoRefl::Type>, void *>;
        std::function<Target()> resolve;
        std::any identity;
        /** @brief Field path relative to the root object. */
        std::string path{};
        AnnoRefl::Var owned_var{};
        /** @brief Reflected type of a borrowed reference result. */
        std::shared_ptr<const AnnoRefl::Type> pinned_type{};
        void *pinned_value{nullptr};

        /**
         * @brief Resolve the target against its live root.
         *
         * @return The type and address, or an empty pair for an expired target.
         */
        std::pair<std::shared_ptr<const AnnoRefl::Type>, void *> Resolve();

        /** @brief Check whether the proxy target has expired. */
        bool IsDead();

        ScriptObjectRef() = default;

        ScriptObjectRef(ScriptObjectRef &&) noexcept = default;

        ScriptObjectRef &operator=(ScriptObjectRef &&) noexcept = default;
        ScriptObjectRef(const ScriptObjectRef &) = delete;
        ScriptObjectRef &operator=(const ScriptObjectRef &) = delete;

        /**
         * @brief Resolve a nested field through the same root.
         *
         * @param name Field name.
         * @return A reference to the child field.
         */
        ScriptObjectRef Child(const std::string &name) const;
    };

    /**
     * @brief Initialize reflection proxies for a VM.
     *
     * @param L Host VM.
     * @param hooks Optional host conversions and access counter.
     */
    SCRIPT_API void InitializeProxy(lua_State *L, const ProxyHooks *hooks = nullptr);

    /**
     * @brief Push a reflected host proxy.
     *
     * @param L Host VM.
     * @param ref Target resolver.
     * @param name Reflected type name.
     */
    SCRIPT_API void PushObject(lua_State *L, ScriptObjectRef ref, const std::string &name);

    /**
     * @brief Inspect a proxy.
     *
     * @param L Host VM.
     * @param index Stack position.
     * @return Borrowed proxy data or nullptr for other values.
     */
    SCRIPT_API ScriptObjectRef *GetRef(lua_State *L, int index);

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

    /**
     * @brief Describe a value for diagnostics.
     *
     * @param L Host VM.
     * @param index Stack position.
     * @return The Luau type description.
     */
    SCRIPT_API std::string DescribeLuaValue(lua_State *L, int index);
} // namespace Engine::ScriptBridge

#endif // SCRIPT_REFLECTIONBRIDGE_INCLUDED
