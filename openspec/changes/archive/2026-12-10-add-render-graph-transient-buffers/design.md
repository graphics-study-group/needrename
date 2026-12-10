## Context

The render graph already gives transient textures a two-phase lifecycle: declaration records a desc behind a positive handle (`RenderGraphBuilder::ResourceStorage::texture_creation_info`), compilation creates the GPU objects and hands ownership to `RenderGraph2ExtraInfo`, and pass bodies resolve handles through `GetInternalTextureResource`. Buffers only have the import half of that story, and although the builder already synthesizes per-buffer `vk::BufferMemoryBarrier2` state for every handle a pass declares (`RenderGraphBuilder.cpp:673-730`, driven by the complete access→mask table in `MemoryAccessHelper.hpp:8-41`), `RenderGraph::Record` discards all but the first barrier and re-emits it as one collapsed `MemoryBarrier2` (`RenderGraph.cpp:124-128`). The topology layer needs no work: `AnalysisDependency` already carries the transient-buffer branch, including the read-before-write reversal warning. See proposal.md for why.

Constraints that shape the approach:

- Handle signs are the ownership contract (`RGAttachmentDesc.h`): positive = graph-owned transient, negative = imported, 0 = the `SetGlobalAccess` pseudo-handle. One `resource_counter` serves all resource kinds.
- `rhi-buffer-reallocation` guarantees in-place storage replacement, which is what makes the existing `const DeviceBuffer *` import mapping safe; it also guarantees a released allocation takes the retirement path rather than freeing under in-flight submissions.
- `rhi-buffer-capacity` declares `GetSize()` reports capacity and consumers must pass logical bounds explicitly — a graph-declared buffer size is exact, and the graph never derives any logical bound from it.
- The WebGPU backend records no per-resource barriers by design; all barrier synthesis on the builder is already inside `#if defined(ENGINE_RHI_BACKEND_VULKAN)`.
- GPU physics bypasses render graphs entirely (direct dispatches onto the encoder with manual `DispatchBarrier`); its only contact point is the rendering graph importing the physics-written buffer with `prev_access`.

## Goals / Non-Goals

**Goals:**

- Mirror the texture declaration→materialization→resolution pipeline for buffers with the smallest possible surface: one request API, one storage field, one materialization step, one resolver.
- Emit every per-handle buffer barrier the builder already computes, replacing the collapsed single-barrier emission, for imported and transient handles alike.
- Keep the change purely additive for graphs that request no buffers.

**Non-Goals:**

- No resizable / scale-based buffer variant (fixed size only; the `RequestBuffer` name leaves room for a future `RequestResizableBuffer`).
- No change to dependency analysis, topological sort, cross-queue grouping, or pass merging.
- No upgrade of buffer barrier *stage* precision beyond the current `AffinityToPipelineStage(actual_type)` source/destination stage guess (see Decisions).
- No async compute execution, no pass pruning, no script-system code.

## Decisions

**D1 — Request desc is `(BufferType usage, size_t size)` plus a trailing debug name.** This maps one-to-one onto `DeviceBuffer::CreateUnique(allocator, type, size, name)`, and hides the allocator from graph authors exactly as the texture request hides `DeviceContext` details. Alternative: accept a full RHI creation struct — rejected because it would leak allocator and mapping concerns into the graph's declaration surface.

**D2 — Transient buffer handles come from the existing `resource_counter`, positive.** The sign convention is the ownership contract, and `AnalysisDependency`'s transient branch (`rid > 0`) already keys on it. A separate counter namespace was considered and rejected: it would fork the "handle means ownership" rule for no gain.

**D3 — Ownership follows the texture precedent, not the RAII handle system.** Materialized buffers live in a new `RenderGraph2ExtraInfo::transient_buffer_storage` map of `unique_ptr<DeviceBuffer>`, and their raw pointers merge into the existing `buffer_mapping` (which stays `const DeviceBuffer *`). The `raii-render-resource-handle` capability governs the three refcounted resource managers and is deliberately untouched: a frame-transient resource with exactly one owner has no refcounting to do. Destruction safety is inherited: the allocation release takes the retirement path (`rhi-buffer-reallocation`), so a graph destroyed after submit does not free storage under an in-flight submission — the same reasoning the transient texture storage already relies on.

**D4 — Materialization happens at the end of `BuildRenderGraph()`, beside texture materialization.** A `MaterializeRenderBuffers` step mirrors `MaterializeRenderTargetTextures` (`:204-217`): create each declared buffer via `DeviceBuffer::CreateUnique(system.GetAllocatorState(), ...)`, fill `transient_buffer_storage`, merge into `buffer_mapping`. Materializing after barrier synthesis keeps the compile a single phase and matches the texture ordering; nothing in barrier synthesis needs the live object (masks come from declared accesses, not from the buffer).

**D5 — Per-buffer emission resolves through one accessor.** `RenderGraph::Record` iterates `subpass.buffer_barriers`: handle 0 contributes its masks as a `vk::MemoryBarrier2` (it names no buffer — that is its meaning), every other handle resolves through the same `GetInternalBufferResource` the pass bodies use, and the barrier's `buffer` field is filled with `ToVulkanBuffer(buffer->GetBuffer())`. After the D3 merge, `buffer_mapping` covers imported and transient handles uniformly, so emission has no case split. Alternative: keep the collapsed global barrier as a fallback — rejected; it is the defect being fixed, and a global memory barrier also over-synchronizes every unrelated resource.

**D6 — Buffer barrier stages stay affinity-based.** The buffer synthesis keeps deriving `src_stage`/`dst_stage` from `AffinityToPipelineStage(actual_type)` (broad: eAllGraphics / eComputeShader / eAllTransfer) rather than upgrading to the finer per-access `GuessPipelineStageFromAccess` the texture path uses. This is conservative-correct and keeps the behavioral delta for existing imported-buffer users minimal; a later change can narrow stages once per-handle emission is proven under validation layers.

**D7 — Two-layer test strategy.** (a) Extend the portable `new_rendergraph_test.cpp` (registered for every backend, names no backend types) with requested buffers: declare two, wire a write→read `UseBuffer` chain through passes, compile. (b) A new Vulkan-only headless test following `headless_compute_test.cpp`: request a transient storage buffer, dispatch a compute kernel into it, record a copy into a readback-capable buffer inside a second pass (exercising the cross-pass barrier), submit, `WaitForIdle`, verify contents. Registered under the `ENGINE_RHI_BACKEND_VULKAN` block of `test/engine/headless/CMakeLists.txt` since it names Vulkan submission types.

**D8 — Stale documentation is corrected with the code.** The `UseBuffer` note claiming drivers lack buffer-granularity synchronization (`RenderGraphPass.h:125-127`) is rewritten to describe precise barriers; the `RenderGraph.cpp:124` TODO is removed by the emission change itself.

## Risks / Trade-offs

- [A pass declares usage on a handle that resolves to nothing at record time] → The builder already asserts mapping existence for textures at compile; buffers get the same treatment, and `GetInternalBufferResource` returning null is the same programming-error contract `GetInternalTextureResource` has.
- [Emission changes barrier behavior for existing imported-buffer users (physics hand-off, `ComplexRenderGraphBuilder`)] → The change is strictly narrowing: each buffer keeps its own masks instead of whichever one unordered iteration happened to put first, so hazards that were silently dropped become synchronized. Existing headless compute tests (imported buffers, multi-pass) and the model-matrices import path are the regression canaries.
- [Over-synchronization cost] → Per-handle `BufferMemoryBarrier2` with affinity-based stages is broader than theoretically minimal stages; accepted for now (D6) as the conservative side of the trade.
- [Transient buffer requested but never used] → Still materialized, matching texture behavior; wasted allocation, never a correctness issue. Pruning is out of scope.

## Migration Plan

None. The API is additive and no existing builder calls it. The emission change replaces a known-incorrect collapsed barrier with per-handle barriers; a revert restores the old behavior with no data or interface migration.
