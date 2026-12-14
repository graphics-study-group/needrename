# Design

## Context

Apply after introduce-framework-system-manager and archive in that order. The compatibility getters allow external owners to affect destruction.

## Goals / Non-Goals

Bound system storage to the manager. Keep MainClass ownership, graph access and component construction unchanged.

## Decisions

Store a type-erased unique owner and an adjusted public pointer for interface lookup. Keep stop hooks for pre-destruction work such as clearing borrowed contexts and unregistering scenes. Register the window before rendering so the renderer can borrow it. Use GetSystem for required dependencies and TryGetSystem for optional or shutdown paths.

## Risks / Trade-offs

Borrowed addresses expire at retirement. Remove post-shutdown dereferences and verify missing services, rollback and headless startup. SDK clients must rebuild.
