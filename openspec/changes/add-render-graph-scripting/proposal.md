## Why

The hardcoded render-graph builders are self-documented placeholders: `ComplexRenderGraphBuilder.h` carries "TODO: Need better way to manage the render graph", and the framework-module spec records it as "a placeholder to be moved into the scripting system once it exists". With the script runtime landed, pipelines can be authored as scripts — declaring resources, passes, and high-level draw commands — backend-agnostic, editable without engine recompiles, with all topology, barrier synthesis, and transient lifetimes still owned by the C++ graph compiler.

## What Changes

- A script-facing render-graph facade: builder operations (request transient textures with window-relative scale, request transient buffers, import external resources with declared previous access, declare passes with affinity/accesses/attachments/load-store), and pass functions as script callbacks receiving a command-recording table (`DrawRenderers`, `DrawMesh`, `Blit`, skybox/GUI one-liners, string-keyed compute dispatch).
- A pipeline-script kind owning the whole frame graph: a script builds, the compiled graph installs through the existing `MainClass::SetRenderGraph` seam atomically — a failed build keeps the previous graph.
- `LevelAsset` gains an optional `pipeline_script` asset reference; levels without it fall back to the existing C++ default builder.
- Pilot: the default pipeline (shadow cascades via a shared script module, main lit pass, bloom compute, GUI overlay, diagnostic toggles) is ported to a shipped pipeline script; the C++ default builder moves onto a deprecation path (removal is a follow-up after the pilot soaks).
- The present texture's last access stays engine-derived (requires the last-access direct fix to land first), so scripts never author present synchronization.
- CI: a ctest runs `luau-analyze` over the shipped pipeline scripts and definitions.

## Capabilities

### New Capabilities

- `render-graph-scripting`: the script-authored pipeline surface and its red lines, whole-graph ownership with atomic install, level pipeline selection, pass-callback execution with error containment, and the pilot port with its acceptance criteria.

### Modified Capabilities

(none — `LevelAsset`'s new optional field is additive to scene serialization (absent = existing behavior); the graph compiler, `render-graph-transient-buffers`, and backend specs are consumed, not changed.)

## Impact

- Code: `engine/Script/` (facade closures, pass-callback wrappers, pipeline-script kind), `engine/Framework/Scene/LevelAsset.h` (optional field), `builtin_assets/` (shipped pipeline script + its ScriptAsset), CI/ctest (analyze test). `ComplexRenderGraphBuilder` gains deprecation notes and remains the fallback.
- Red lines unchanged: scripts gain no barrier, descriptor-set, frame-lifecycle, or present-access authoring surface; the facade wraps `RenderGraphBuilder`/`CommandBuffer`/`ComputeKernel::Dispatch` only.
- Dependencies: `add-reflection-method-metadata` + `add-engine-script-runtime` (facade rides the runtime and proxy), and the present-last-access direct fix (scripts install graphs whose last pass writes vary by pipeline).
- Resize behavior is inherited unchanged: resizable textures and record-time extents mean script-declared graphs need no resize rebuild path.
