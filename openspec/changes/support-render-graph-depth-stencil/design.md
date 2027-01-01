# Design

## Context

`RenderGraphBuilder::AnalysisDependency` currently compares pairs of uses and can swap a transient read with a later write. This also reverses valid overwrites. `RenderGraphPassBuilder` assigns one access value per handle, so an attachment can replace a sampled use. A default attachment access includes both read and write bits even for a clear.

`RenderGraphFacade` reads a stencil clear value and material templates already describe stencil faces. The remaining path has gaps. Render target classification is depth-only, Vulkan omits the stencil attachment format and rendering attachment, and WebGPU fixes the faces to Always/Keep. A parseable asset alone cannot establish pixel behavior.

## Goals / Non-Goals

Give native and scripted passes the same ordering and depth-stencil behavior. Keep the public resource handle stable and the graph independent of lighting policy. Limit tracking to logical resources and depth/stencil aspects. Arbitrary overlapping mip ranges, resource renaming, alias analysis, MSAA resolves and a new queue scheduler are outside this change.

## Decisions

### Infer versions in declaration order

Normalize each pass before analysis. Collapse duplicate compatible declarations and retain all relevant stage and access bits. For each resource or tracked aspect, keep content validity, the last writer and all readers since that write. An import carries its external content contract and prior access. A transient starts undefined. The global buffer synchronization marker stays outside content tracking.

| Declaration | Value consumed | Required predecessors | Result |
| --- | --- | --- | --- |
| A writes | None | Prior users if any | v1 |
| B samples | v1 | A | v1 |
| C samples | v1 | A | v1 |
| D loads and stores | v1 | A, B, C | v2 |
| E samples | v2 | D | v2 |

A read depends on the last writer. A write waits for the previous writer and all outstanding readers, even if it overwrites everything. For a combined update, collect predecessors from the incoming state once, exclude the current pass and then publish its write. The version number is conceptual. Explicit version handles would be useful for selecting an older value after an overwrite, which this API does not offer.

### Separate content requirements from synchronization

Load consumes the previous version. Clear defines fresh contents. Discard on entry permits a full overwrite but cannot supply a previous value. Require scripts to clear or load when uncovered pixels matter. A stored declared write defines the next result. Discard on exit invalidates the result while retaining its access history. Read-only uses preserve existing contents. Test and blend accesses still contribute to synchronization even after a clear.

Construct edges before topological sorting. Derive barriers, external transitions, queue dependencies and final access from the compiled schedule. Accumulate relevant reader stages before a write. Read-only uses may still require layout or ownership transitions. Keep per-buffer Vulkan barriers and WebGPU's implicit synchronization model. Verify recorded callbacks and GPU results because pass summaries can follow declaration order.

### Use one portable texture with distinct views

Offer a logical `Depth24PlusStencil8` request. Check Vulkan support for both sampling and attachment use on D24_UNORM_S8_UINT or D32_SFLOAT_S8_UINT. Use WebGPU depth24plus-stencil8. Gate any explicit depth32float-stencil8 request on feature support. Diagnose unavailable or unknown formats at the script boundary. Preserve D32SFLOAT for ordinary depth and shadow arrays.

Classify formats by aspects through texture creation, usage flags, render-target allocation, attachment signatures, view caches and resize. Use the full attachment view for tests and a depth-only sampled view for raw fetches. Include aspect and resource identity in cache keys. This avoids a depth copy and keeps stencil associated with the visible sample.

### Carry state through the entire graphics path

Extend the existing depth attachment descriptor and Luau declarations with per-aspect actions and read-only flags. Keep the existing depth-only spelling. For a combined target require explicit stencil intent. Read-only implies preserve with no clears or discards. Reject conflicting writable sampling and incompatible template writes. Support both aspects read-only together as the portable sampling case. Diagnose any unsupported mixed mode.

| Layer | Required behavior |
| --- | --- |
| Graph and RHI | Preserve both roles in either declaration order. Carry independent clear values, actions and read-only state into rendering. Match pipeline formats to the actual attachment. |
| Vulkan | Provide both dynamic-rendering attachment descriptions over the same view. Use a compatible read-only layout for rendering, transition and sampled descriptor. Include early and late tests and shader reads in synchronization. |
| WebGPU | Set read-only flags and leave load/store operations undefined for read-only aspects. Translate front/back face operations and masks, and apply the active reference at draw time. Diagnose differing face masks or references that cannot be represented. |
| Shader bindings | Distinguish raw depth loads from shadow comparisons in reflection, baked WGSL and binding layouts. Validate the depth sample type and compatible sampler or sampler-free load. |

Stencil references and masks come from template state. Preserve them across pipeline caching or apply dynamic state explicitly on every change. Avoid assuming that a zero reference is the only supported value.

## Risks / Trade-offs

- Existing out-of-order tests may mask a dependency regression → reorder valid fixtures and keep a negative case for the former behavior.
- Declared writes cannot prove complete pixel coverage → clear targets used as backgrounds and test untouched areas.
- Backend defaults can pass structural tests while dropping stencil → read back color produced by stencil tests and exact depth fetches on both backends. Use native fixtures so stage 1 can ship alone.

## Migration Plan

Move every consumer after its intended producer or import initialized contents. Preserve the default forward frame, shadow-only targets, model matrix imports, GUI loads and diagnostic variants. Update the transient-buffer reversal and compatibility rules together. Roll back the graph and backend contract together if required, keeping reordered fixtures valid.
