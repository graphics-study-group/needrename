-- The engine's script base class, for tooling.
--
-- This is the declaration half of the `engine://ScriptBehaviour` module the VM
-- preloads: a script's class table inherits it, so every instance has these helpers
-- without requiring anything, and may override any of them. The module itself is
-- embedded in the runtime (engine/Script/ScriptBaseModule.h); this file is what
-- `luau-analyze` and a language server read.
--
-- Every script instance also carries these raw fields, which is how a script reaches
-- engine state:
--   component   the ScriptComponent that owns the instance (a proxy)
--   gameObject  that component's parent GameObject (a proxy)
-- and its declared properties, merged from the class defaults and the scene's values.

declare extern type ScriptBehaviour with
    -- The parent GameObject's component of the given class, or nil when it has none.
    -- The class name is the reflected type name, e.g. "Engine::TransformComponent".
    function GetComponent(self, className: string): Engine_Component?
    -- Write a line to the engine log.
    function Log(self, message: string)
end

declare Engine_Instance: ScriptBehaviour
