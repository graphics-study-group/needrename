-- Framework component instances inherit these helpers and carry component and gameObject proxies.

declare extern type ScriptBehaviour with
    -- Look up a sibling by reflected class name.
    function GetComponent(self, className: string): Engine_Component?
    function Log(self, message: string)
end

declare Engine_Instance: ScriptBehaviour
