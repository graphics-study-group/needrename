## Context

The graph compiler already owns every hard part (topological ordering, cycle detection, barrier synthesis, transient materialization and lifetime, cross-queue grouping — `engine/Render/Pipeline/RenderGraph/`), and transient buffers exist (`render-graph-transient-buffers`). The high-level command surface exists (`CommandBuffer::DrawRenderers` tag-dispatch, `BlitColorImage`, string-keyed `ComputeKernel::Dispatch`). Scripts install through `MainClass::SetRenderGraph`. See proposal.md for motivation; the script runtime and method metadata land in prerequisite changes.

## Goals / Non-Goals

**Goals:**

- A thin facade: one C closure per builder/command operation over the existing C++ API — no parallel scripting graph model.
- Atomic graph swaps; scripts never author synchronization.
- The pilot port as the proof, with an automated (not eyeball-only) equivalence check.

**Non-Goals:**

- Per-pass contribution to C++-built graphs (whole-graph ownership only; sub-pipelines compose as script modules).
- Async-compute execution semantics (affinity declarations remain forward-compatible markers), pass culling, or any compiler behavior change.
- Editor pipeline migration (the editor graph stays C++ for now).

## Decisions

**D1: Imperative facade mirroring the C++ builder one-to-one.**
Scripts call `rg:CreateTexture(desc, scaleX, scaleY)`, `rg:AddPass(...)`, etc. — direct closures over `RenderGraphBuilder`. A table-driven declarative schema was rejected: pass bodies are inherently imperative (record-time draw commands), so a declarative layer would wrap an imperative core without removing any concept, only adding one.

**D2: Pass functions are Lua callbacks behind the existing `std::function` seam.**
`SetPassFunction` receives a small C++ lambda holding a VM reference to the script callback; per frame the lambda performs one boundary call handing the callback a command-recording table (a proxy over `CommandBuffer` exposing the high-level subset). Frame cost is one call per pass — bounded by pass count, with all heavy work (renderer iteration) staying in C++.

**D3: Red lines by omission, not by policing.**
The facade simply never binds barrier, descriptor-set, frame-manager, or present-access operations; `GetNativeRenderPass`-style escape hatches stay unexposed. This matches the runtime proxy's stance: engine red-line types are unreflected by construction.

**D4: Atomic install with engine-derived present access.**
Build-and-compile happens entirely before `SetRenderGraph` is called; failures keep the old graph (already the shape of the seam — `SetRenderGraph` receives an owning `unique_ptr` only on success). Present last access comes from the compiled graph (the prerequisite direct fix) — with script pipelines varying their final pass (bloom on/off, GUI on/off), caller-side constants are provably wrong, so the derivation moves into the graph where the topology lives.

**D5: `LevelAsset.pipeline_script` optional field; fallback preserved.**
Absence keeps the C++ default builder — migration is per-level, one project at a time, and both builders produce the same `RenderGraph` type so the seam is indifferent to authorship. The editor app (which builds its own graph) is untouched.

**D6: Pilot acceptance via structural equivalence, not pixels.**
The script drives the same builder calls, so compiled-graph structure (pass names, declared accesses) is the honest comparison; pixel-identity would only add float-order fragility. The check is an automated test compiling both graphs and diffing pass lists; feature-parity checklist, validation-clean (including resize — resizable RTTs and record-time extents mean no rebuild path is needed), and a recorded manual A/B complete acceptance.

**D7: Shared sub-pipelines are plain script modules.**
Shadow cascades port as a script module function mirroring the C++ `AddShadowCascadePasses` helper (slot importing stays: light slots are imported unconditionally so lights can appear without graph rebuilds). This validates the composition story without new engine surface.

**D8: CI analyze as a ctest.**
The test invokes the host `luau-analyze` over shipped pipeline scripts with engine declarations; native presets run it, the browser preset has tests disabled by design. Analyzer/VM same-version lockstep is inherited from the vendored pin.

## Risks / Trade-offs

- [Partial-frame recording on pass errors] -> deliberately kept (a half-recorded declarative pass yields a visual gap, not a torn loop); the pass is disabled after first error, so the window is one frame.
- [Facade/C++ builder drift] -> the pilot's structural-equivalence test pins the script to the C++ builder's shape; any C++ builder change that breaks parity fails the test.
- [Present-access dependency ordering] -> the direct fix must land first; the facade task list enforces the ordering and the equivalence test would fail loudly otherwise.

## Migration Plan

Facade and pipeline kind first (headless two-pass script graph), then level selection, then the pilot port with the equivalence test, then CI. The C++ default builder keeps working as fallback throughout; its removal (with editor-graph migration) is an explicit follow-up change after the pilot holds in real use.

## Open Questions

(none)

## Verification notes

- Structural equivalence is automated: `test/engine/headless/script_pipeline_pilot_test`
  compiles the shipped script's graph and `ComplexRenderGraphBuilder`'s graph and
  compares pass names and declared access roles pass by pass, then records three
  headless frames of the script graph. `RenderGraph::GetPassSummaries()` exists for
  exactly this comparison.
- The facade's red lines are checked by the declaration shipped to tooling: no
  barrier, descriptor-set, frame-lifecycle or present-access entry point exists to
  type against, and the shipped pipeline script is strictly type-checked.
- `luau_analyze_pipeline_scripts` runs the engine's analyzer (strict mode) over the
  shipped pipeline scripts with the engine and facade declarations on every native
  test run.
- Two acceptance items need a hosted run and are recorded as manual steps rather
  than claimed: the windowed visual A/B against the C++ default, and a Vulkan
  validation run across a window resize. The headless frames already record under
  the validation layers.

