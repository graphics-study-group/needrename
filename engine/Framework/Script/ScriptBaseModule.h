#ifndef SCRIPT_SCRIPTBASEMODULE_INCLUDED
#define SCRIPT_SCRIPTBASEMODULE_INCLUDED

namespace Engine::detail {
    /** @brief URI prefix for Framework modules. */
    constexpr const char *ENGINE_MODULE_SCHEME = "engine://";

    /** @brief Base module for script components. */
    constexpr const char *SCRIPT_BEHAVIOUR_MODULE = "engine://ScriptBehaviour";

    /** @brief Luau helpers inherited by component instances. */
    constexpr const char *SCRIPT_BEHAVIOUR_SOURCE = R"LUAU(
local ScriptBehaviour = {}

function ScriptBehaviour:GetComponent(className)
    return Engine.GetComponent(self.gameObject, className)
end

function ScriptBehaviour:Log(message)
    Engine.Log(tostring(message))
end

return ScriptBehaviour
)LUAU";

} // namespace Engine::detail

#endif // SCRIPT_SCRIPTBASEMODULE_INCLUDED
