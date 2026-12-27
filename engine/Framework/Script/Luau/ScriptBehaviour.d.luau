export type ScriptBehaviour = {
    read gameObject: Engine_GameObject,
    read component: Engine_Component,
    GetComponent: <T>(ScriptBehaviour, ComponentToken<T>) -> T?,
    GetComponents: <T>(ScriptBehaviour, ComponentToken<T>) -> {T},
    Log: (ScriptBehaviour, string) -> (),
}
