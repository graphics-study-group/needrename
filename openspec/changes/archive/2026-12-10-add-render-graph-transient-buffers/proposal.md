## Why

The render graph gives textures a declare-and-forget lifecycle (`RequestRenderTargetTexture` → compile-time materialization → graph-owned destruction), but buffers only have the import path: a caller must allocate, own, and destroy every `DeviceBuffer` it feeds to the graph. The upcoming script system needs a `CreateBuffer`-level high-level declaration API for its pipelines, and the graph is the natural owner of such frame-transient storage.

A second, independent defect rides along: `RenderGraph::Record` collapses every per-buffer barrier a pass declares into a single global `MemoryBarrier2` taken from the *first* barrier of an unordered iteration — so a pass that uses two or more buffers leaves every other buffer's hazard unsynchronized (`RenderGraph.cpp:124-128`, whose TODO admits this). The builder already synthesizes correct per-buffer `vk::BufferMemoryBarrier2` state; only the emission is missing.

## What Changes

- Add `RenderGraphBuilder::RequestBuffer(desc, name)` returning a positive `RGBufferHandle`: a transient buffer whose desc is recorded at declaration time and materialized once at `BuildRenderGraph()` via `Rhi::DeviceBuffer::CreateUnique`. Fixed size only in this change; no resizable variant.
- Store materialized buffers in `RenderGraph2ExtraInfo` (a `transient_buffer_storage` map of `unique_ptr<DeviceBuffer>`, mirroring the texture precedent) and merge their pointers into the existing `buffer_mapping`.
- Add `RenderGraph::GetInternalBufferResource(handle)` so pass bodies resolve their declared buffers at record time, mirroring `GetInternalTextureResource`.
- Emit real per-buffer `vk::BufferMemoryBarrier2` in `RenderGraph::Record` for every handle a pass declares (imported and transient alike), replacing the collapsed single-`MemoryBarrier2` path. The special handle 0 (`SetGlobalAccess`) keeps its global `MemoryBarrier2` semantics.
- Update the stale doc comments that claim drivers do not support buffer-granularity synchronization (`RenderGraphPass.h` `UseBuffer` note) and the emission TODO.
- Add a portable render-graph smoke test (declare → write → read chain) and a Vulkan headless compute test that dispatches into a transient buffer and verifies the contents through a readback copy.
- Zero changes to dependency analysis, topological ordering, cross-queue grouping, and the WebGPU backend (barrier synthesis is already inside the Vulkan-only path); zero changes to the physics execution path, which bypasses render graphs entirely.

## Capabilities

### New Capabilities

- `render-graph-transient-buffers`: transient buffer declaration, compile-time materialization, graph ownership and destruction, record-time resolution, and per-buffer precise barrier emission for all render-graph buffers.

### Modified Capabilities

(none — `rhi-buffer-capacity` and `rhi-buffer-reallocation` constrain the new code but their requirements are unchanged; the physics-RG separation contract is preserved, not altered.)

## Impact

- Code: `engine/Render/Pipeline/RenderGraph/` — `RenderGraphBuilder.{h,cpp}` (request + materialize), `RenderGraph.{h,cpp}` (resource resolution + barrier emission), `RenderGraphStruct.hpp` (storage field), `RenderGraphPass.h` (comment only). Tests under `test/engine/headless/` plus its `CMakeLists.txt`.
- Backends: Vulkan-only barrier emission, unchanged WebGPU behavior (it records no barriers by design).
- Callers: purely additive — existing builders import buffers and declare no transient ones, so their compiled behavior changes only in that imported buffers now receive precise per-buffer barriers instead of riding the collapsed global one (strictly more correct, verified against validation layers).
- Systems intentionally untouched: GPU physics (records directly to the encoder, owns its own `ComputeBuffer`s; the model-matrices hand-off via `ImportExternalResource(..., prev_access)` keeps its contract), pass pruning, async compute execution.
