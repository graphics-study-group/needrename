# Proposal

## Why

Luau can bind graph resources by name for a compute dispatch, yet a graphics draw still depends on scene meshes or a specialized command. A host also cannot rely on its pipeline choice surviving a level load. Both constraints limit what a project can express in a pipeline asset.

## What Changes

- Add `DrawFullscreen` with a graphics material template and named image or buffer inputs. Support several draws in a graphics scope, the active camera, scene data, shadow resources and offscreen target extents.
- Keep graph declarations separate from shader binding. Reuse the resource table conventions of `Dispatch` and validate the bindings against declarations and shader reflection.
- **BREAKING** Remove `LevelAsset::m_pipeline_script` and implicit installation on load. Ignore legacy references on read and omit them on save. Move the choice to the host, keeping the builtin forward default and atomic installation.
- Keep pipeline scripts under the existing builtin or project asset mounts. A host can select the path in C++ before initialization. Startup configuration and live switching are deferred.

## Capabilities

### New Capabilities

- `fullscreen-graphics` defines template-based fullscreen draws, resource binding, target sizing and lifecycle.

### Modified Capabilities

- `render-graph-scripting` extends the facade and replaces level-driven installation with host selection.
- `default-render-pipeline` retains the forward default under host control and removes level precedence.
- `physics-app` preserves a host-installed graph or installs the default when committing a scene.

## Impact

Stage 2 builds on `support-render-graph-depth-stencil` for combined read-only attachments and graph validation. It is independently demonstrable with a small offscreen effect and a level transition. Changes touch Framework, Render, Luau types, level serialization, PhysicsApp, examples, script tests and authoring docs. Existing levels that choose a custom script need a host-side selection before resaving. No deferred assets or material classification policy are required.
