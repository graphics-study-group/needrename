-- Component tokens select nullable native proxies.
declare extern type Engine_Component with
end
declare extern type Engine_CameraComponent extends Engine_Component with
end
declare extern type Engine_CameraToken with
end

type Options = {min: number?, max: number?, description: string?}
declare Engine: {
    Time: {GetDeltaTime: () -> number},
    Log: {Info: (string) -> ()},
    CameraComponent: Engine_CameraToken,
    Property: {
        Number: (number, Options?) -> {default: number},
        Boolean: (boolean, Options?) -> {default: boolean},
        String: (string, Options?) -> {default: string},
        Vector: (vector, Options?) -> {default: vector},
        GameObject: () -> {default: Engine_GameObject?},
        Component: (Engine_CameraToken) -> {default: Engine_CameraComponent?},
        Enum: <T>(T) -> {default: T},
    },
}
