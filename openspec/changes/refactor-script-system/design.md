## Context

A single ScriptRuntime currently handles component, editor and pipeline operations through raw Luau calls. Native builds use DLLs and browser builds static libraries.

## Goals / Non-Goals

Isolate ownership and make public contracts explicit. Exclude hot reload, parallel groups, generic external SDK support and ArrayField redesign.

## Decisions

1. Move asset ownership upward. Keep module identity separate from source-content compilation keys and VM-local exports. Do not share mutable state between environments.
2. Stop before erasing handles. Distinguish a play session ending from physical destruction. Use Ready, Running, Failed and Stopped transitions. Keep Init and Tick serial.
3. Separate configuration, instance state and public proxies. Native values copy, references resolve by handle and transient contexts expire after calls.
4. Keep generic reflection independent of Luau. Compile generated fragments in the host and assemble declarations per environment.

## Risks / Trade-offs

Separate states cost memory but preserve pipeline callbacks across game resets. Guard against stale handles, schema drift, stale generated files and accidental API exposure with negative tests.

## Migration Plan

Land P0 before behaviour changes, then P1 and P2. Migrate bundled assets in place retaining metadata IDs. Roll back source and fixtures together if regression checks fail.
