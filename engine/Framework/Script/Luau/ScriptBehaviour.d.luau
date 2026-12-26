export type ScriptBehaviour = {
    read gameObject: Engine_GameObject,
    read component: Engine_Component,
    GetComponent: (ScriptBehaviour, Engine_CameraToken) -> Engine_CameraComponent?,
    GetComponents: (ScriptBehaviour, Engine_CameraToken) -> {Engine_CameraComponent},
    Log: (ScriptBehaviour, string) -> (),
}
