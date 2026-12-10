-- The engine facade every script can call, for tooling.
--
-- This is the declaration half of the `Engine` global the VM registers
-- (engine/Script/ScriptRuntime.cpp): a table of plain functions, called with dot
-- syntax. Every object it hands back is a reflection proxy whose type comes from the
-- module declarations shipped beside this file.

declare Engine: {
    Log: (message: string) -> (),

    -- The named component of a game object, or nil when it has none. Asking for a
    -- base class finds derived components too.
    GetComponent: (gameObject: Engine_GameObject, className: string) -> Engine_Component?,

    -- The game object a component belongs to.
    GetGameObject: (component: Engine_Component) -> Engine_GameObject?,
}
