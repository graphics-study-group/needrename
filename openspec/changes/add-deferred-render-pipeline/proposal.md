# Proposal

## Why

The builtin forward script is the only complete scene pipeline shipped today. A second pipeline should render the same opaque PBR and Blinn-Phong scene while demonstrating how a project can supply its own lighting shaders and schedule them in Luau.

## What Changes

- Ship `builtin://pipeline/deferred_pipeline.asset` and its Luau sidecar as an opt-in alternative. Keep `builtin://pipeline/default_pipeline.asset` as the forward default.
- Extend the existing material libraries with `GBuffer` templates. Keep `Lit`, `Shadowmap` and material instance data compatible.
- Use the agreed C1 approach. The script records one lighting pass with an explicit fullscreen draw per shading model. Stencil identifies the visible model, and each template supplies its own lighting shader.
- Split the shared shader includes while preserving `interface.glsl` as a compatibility entry point. Share surface evaluation, light evaluation and cascade behavior between the two paths.
- Exercise mixed opaque materials, moving objects, shadows, background, post-processing, GUI and resize on both backends. Document adding a project shading model through assets.

## Capabilities

### New Capabilities

- `deferred-render-pipeline` defines the opt-in frame, geometry-to-lighting contract, stencil routing, shader compatibility and extension path.

### Modified Capabilities

- `render-graph-model-matrix-input` aligns the documented model matrix slot with the shipped scene and shader layout, preserving the existing storage and frame ownership contract.

## Impact

Stage 3 requires `support-render-graph-depth-stencil` and `add-scripted-fullscreen-passes`. The production work belongs in script, material library, template and shader assets. Tests, shader packaging checks and Wiki updates accompany those assets. The renderer keeps generic draw services and existing scene ownership. Transparency, particles, special forward passes, an automatic model registry, editor integration and larger light budgets are out of scope.
