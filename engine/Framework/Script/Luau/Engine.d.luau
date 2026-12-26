-- Component tokens select nullable native proxies.
declare extern type Engine_Component with
end
declare extern type Engine_CameraComponent extends Engine_Component with
end
export type ComponentToken<T> = { read __componentType: T }
declare extern type Engine_ScriptComponent extends Engine_Component with
end
declare extern type Engine_LightComponent extends Engine_Component with
end
declare extern type Engine_TransformComponent extends Engine_Component with
end
declare extern type Engine_RigidBodyComponent extends Engine_Component with
end

type Options = {min: number?, max: number?, description: string?}
declare Engine: {
    Time: {GetDeltaTime: () -> number},
    Log: {Info: (string) -> ()},
    Input: {IsKeyDown: (number) -> boolean},
    Key: {W: number, A: number, S: number, D: number, Space: number},
    CameraComponent: ComponentToken<Engine_CameraComponent>,
    ScriptComponent: ComponentToken<Engine_ScriptComponent>,
    LightComponent: ComponentToken<Engine_LightComponent>,
    TransformComponent: ComponentToken<Engine_TransformComponent>,
    RigidBodyComponent: ComponentToken<Engine_RigidBodyComponent>,
    Property: {
        Number: (number, Options?) -> {default: number},
        Boolean: (boolean, Options?) -> {default: boolean},
        String: (string, Options?) -> {default: string},
        Vector: (vector, Options?) -> {default: vector},
        GameObject: () -> {default: Engine_GameObject?},
        Component: <T>(ComponentToken<T>) -> {default: T?},
        Asset: (string) -> {default: string?},
        Enum: <T>(T) -> {default: T},
    },
}
