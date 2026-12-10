#ifndef SCRIPT_SCRIPTBASEMODULE_INCLUDED
#define SCRIPT_SCRIPTBASEMODULE_INCLUDED

// Internal to the Script module: the one engine module preloaded into every VM.
//
// It is written in Luau rather than C so a script author can read it, and it ships
// with the DLL rather than as an asset: the VM needs the base class before asset
// scanning is meaningful, which is the bootstrap cycle this avoids.

namespace Engine::detail {
    /// @brief The prefix reserved for modules the engine preloads into the VM.
    constexpr const char *ENGINE_MODULE_SCHEME = "engine://";

    /// @brief The script base class every script instance inherits from.
    constexpr const char *SCRIPT_BEHAVIOUR_MODULE = "engine://ScriptBehaviour";

    /**
     * The module source.
     *
     * A script's class table gets this table as its own metatable, so a script may
     * use these helpers without requiring anything, and may override any of them.
     */
    constexpr const char *SCRIPT_BEHAVIOUR_SOURCE = R"LUAU(
local ScriptBehaviour = {}

-- The engine facade is the only engine surface a script reaches directly; every
-- object it hands back is a reflection proxy.
function ScriptBehaviour:GetComponent(className)
    return Engine.GetComponent(self.gameObject, className)
end

function ScriptBehaviour:Log(message)
    Engine.Log(tostring(message))
end

return ScriptBehaviour
)LUAU";

    /**
     * The facade's own declarations, for tools (`luau-analyze`) that check a script
     * without a registry: the same surface the VM registers at runtime.
     */
    constexpr const char *ENGINE_FACADE_DEFINITIONS = R"LUAU(
declare extern type Engine_Facade with
    function Log(self, message: string)
    function GetComponent(self, gameObject: Engine_GameObject, className: string): Engine_Component?
end

declare Engine: Engine_Facade
)LUAU";
} // namespace Engine::detail

#endif // SCRIPT_SCRIPTBASEMODULE_INCLUDED
