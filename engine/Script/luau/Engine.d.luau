-- Framework globals for logging and scene access.

declare Engine: {
    -- Elapsed seconds since the previous frame.
    GetDeltaTime: () -> number,
    Log: (message: string) -> (),

    -- Component lookup includes derived types.
    GetComponent: (gameObject: Engine_GameObject, className: string) -> Engine_Component?,

    GetGameObject: (component: Engine_Component) -> Engine_GameObject?,
}
