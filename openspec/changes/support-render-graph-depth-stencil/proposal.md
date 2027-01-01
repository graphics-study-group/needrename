# Proposal

## Why

The graph can move a later overwrite ahead of a reader, changing which pixels or buffer contents it sees. A depth-tested geometry pass followed by a pass that samples depth and tests stencil also needs both uses of the same texture to survive compilation and backend recording.

## What Changes

- **BREAKING** Give declared order meaning for images and buffers. Reject reads of unavailable contents, including a transient read before its first write. Remove the warning and reversal rule.
- Derive dependencies from the last write and intervening readers. Preserve compatible uses within one pass and reject unsupported feedback.
- Carry separate depth and stencil operations from Luau through Render Graph and RHI. Support a portable combined attachment, depth-only sampling, read-only tests, template stencil state and references on Vulkan and WebGPU.
- Verify ordering and visible pixels with small independent fixtures. Keep existing depth-only targets working.

## Capabilities

### New Capabilities

- `render-graph-resource-ordering` governs declared versions, valid contents, dependencies and synchronization.
- `depth-stencil-attachments` governs combined targets, aspect operations, views and draw state across backends.

### Modified Capabilities

- `render-graph-transient-buffers` replaces the explicit reversal rule and narrows the compatibility guarantee to valid ordered graphs.

## Impact

Stage 1 has no prerequisite change. It affects graph compilation, attachment descriptions, target formats and views, Framework script bindings and types, pipeline state, command recording and backend tests. Graphs relying on reversal must declare a producer first or import initialized data. No lighting model, fullscreen scripting command or pipeline selection policy is introduced. Completion gives later stages a tested way to preserve depth and test stencil while reading depth.
