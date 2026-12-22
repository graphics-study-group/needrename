-- Framework globals for logging and scene access.

declare Engine: {
    Log: (message: string) -> (),

    -- Component lookup includes derived types.
    GetComponent: (gameObject: Engine_GameObject, className: string) -> Engine_Component?,

    GetGameObject: (component: Engine_Component) -> Engine_GameObject?,
}
