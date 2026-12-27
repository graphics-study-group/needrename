#ifndef SCRIPT_REFLECTIONBRIDGE_INCLUDED
#define SCRIPT_REFLECTIONBRIDGE_INCLUDED

#include "script_export.h"
#include <any>
#include <functional>

#include <AnnoRefl/Var.h>

#include <memory>
#include <string>
#include <utility>

#include "Binding/ScriptCallContext.h"

namespace AnnoRefl {
    class Type;
}

namespace Engine {
    class ScriptBindingRegistry;
}
namespace Engine::ScriptBridge {
    /** @brief Per-VM hooks for host types and proxy access tracking. */
    struct ProxyHooks {
        const ScriptBindingRegistry *bindings;
        bool (*handles)(const AnnoRefl::Type &);
        bool (*push)(ScriptCallContext *, AnnoRefl::Var &);
        bool (*read)(ScriptCallContext *, int, AnnoRefl::Var &);
        void (*crossing)(ScriptCallContext *);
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
    SCRIPT_API void InitializeProxy(ScriptCallContext *L, const ProxyHooks *hooks = nullptr);

    /**
     * @brief Push a reflected host proxy.
     *
     * @param L Host VM.
     * @param ref Target resolver.
     * @param name Reflected type name.
     */
    SCRIPT_API void PushObject(ScriptCallContext *L, ScriptObjectRef ref, const std::string &name);

    /**
     * @brief Inspect a proxy.
     *
     * @param L Host VM.
     * @param index Stack position.
     * @return Borrowed proxy data or nullptr for other values.
     */
    SCRIPT_API ScriptObjectRef *GetRef(ScriptCallContext *L, int index);

    /**
     * @brief Describe a value for diagnostics.
     *
     * @param L Host VM.
     * @param index Stack position.
     * @return The Luau type description.
     */
    SCRIPT_API std::string DescribeLuaValue(ScriptCallContext *L, int index);
} // namespace Engine::ScriptBridge

#endif // SCRIPT_REFLECTIONBRIDGE_INCLUDED
