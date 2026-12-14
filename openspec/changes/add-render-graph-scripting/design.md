## Context

The graph compiler owns ordering, synchronization and resources. The original facade in `engine/Script/Render/` includes MainClass, WorldSystem and the Framework shadow helper. Moving only ScriptComponent would leave both a link cycle and render dependencies on the standalone VM. The archived reflection metadata supports the binding work.

## Goals / Non-Goals

**Goals:**

- A thin facade: one host binding per builder/command operation over the existing C++ API — no parallel scripting graph model.
- Atomic graph swaps; scripts never author synchronization.
- The pilot port as the proof, with an automated (not eyeball-only) equivalence check.

**Non-Goals:**

- Per-pass contribution to C++-built graphs (whole-graph ownership only; sub-pipelines compose as script modules).
- Async-compute execution semantics (affinity declarations remain forward-compatible markers), pass culling, or any compiler behavior change.
- Editor pipeline migration (the editor graph stays C++ for now).

## Decisions

**D0. Framework owns both sides of a pipeline call**

Place RenderGraphFacade and RenderPipelineScript under `engine/Framework/Script/` with Framework exports. Use the ScriptSystem binding API, with the current VM supplied explicitly, for module loading, callback references, argument conversion and protected calls. MainClass supplies renderer, a borrowed camera query, host options and optional GUI. Resolve the current camera at record time. Keep per-record command access valid only during that call. No reverse dependency or process-global callback registry is needed.

A candidate graph owns its callback references until successful transfer or failure cleanup. Retire graphs only after relevant GPU work is safe. Release references through the originating VM, including on exceptions. Host shutdown drains the graph before the world and VM. Tests owning temporary graphs must release them before Framework shutdown.


**D1: Imperative facade mirroring the C++ builder one-to-one.**
Scripts call `rg:CreateTexture(desc, scaleX, scaleY)`, `rg:AddPass(...)`, etc. — direct closures over `RenderGraphBuilder`. A table-driven declarative schema was rejected: pass bodies are inherently imperative (record-time draw commands), so a declarative layer would wrap an imperative core without removing any concept, only adding one.

**D2: Pass functions are Lua callbacks behind the existing `std::function` seam.**
`SetPassFunction` receives a small C++ lambda holding a VM reference to the script callback; per frame the lambda performs one boundary call handing the callback a command-recording table (a proxy over `CommandBuffer` exposing the high-level subset). Frame cost is one call per pass — bounded by pass count, with all heavy work (renderer iteration) staying in C++.

**D3: Red lines by omission, not by policing.**
The facade simply never binds barrier, descriptor-set, frame-manager, or present-access operations; `GetNativeRenderPass`-style escape hatches stay unexposed. This matches the runtime proxy's stance: engine red-line types are unreflected by construction.

**D4: Atomic install with engine-derived present access.**
Build-and-compile happens entirely before `SetRenderGraph` is called; failures keep the old graph (already the shape of the seam — `SetRenderGraph` receives an owning `unique_ptr` only on success). Present last access comes from the compiled graph (the prerequisite direct fix) — with script pipelines varying their final pass (bloom on/off, GUI on/off), caller-side constants are provably wrong, so the derivation moves into the graph where the topology lives.

**D5. Optional level selection**

A level override attempts atomic installation. Absence requests no install. On fresh startup the host can choose the builtin script or a custom graph. An existing graph is unaffected by a failed build. The editor retains its separate graph.

**D6. Acceptance evidence**

Revision `7716f467` retains the C++ builder and `script_pipeline_pilot_test`. The current `default_pipeline_test` uses captured pass data and `script_pipeline_test` compares a small graph with a C++ twin. Keep both checks. Record the visual comparison and validation run once for both changes in the verification section below.

**D7. Shadow integration**

The shipped script calls `rg:AddShadowCascadePasses`. Framework binds its existing shared shadow helper, keeping slots imported regardless of active lights. Additional sub-pipelines can use ordinary modules.

**D8: CI analyze as a ctest.**
The test invokes the host `luau-analyze` over shipped pipeline scripts with engine declarations; native presets run it, the browser preset has tests disabled by design. Analyzer/VM same-version lockstep is inherited from the vendored pin.

## Risks / Trade-offs

- [Partial-frame recording on pass errors] -> deliberately kept (a half-recorded declarative pass yields a visual gap, not a torn loop); the pass is disabled after first error, so the window is one frame.
- A stale expected pass list can mask drift. Preserve the original revision and review any update to the captured structure.

## Migration Plan

Move the facade and its tests with the Script dependency reversal and direct MainClass installation. Verify clean native and browser builds before separating subsequent changes. Revert that coordinated migration together on failure.

## Verification notes

**Shared windowed acceptance record (cf421389, tasks 3.1, 3.3, 3.4 and builtin 6.4).**

MSVC Debug, Vulkan, RTX 3090. The local harness in build/ab/main.cpp compiled the C++ builder from 7716f467 against the migrated engine with typed getter and DLL annotation adjustments. Both paths used test_project's default level and camera, default background and no skipped stages. The lit sphere, ground shadow, sky and GUI matched. The final composite includes bloom. The golden pass and access test covers bloom and diagnostic skip variants separately.

Each path ran six frames per extent at 1280x720, 960x600 and back to 1280x720. All six pairs of BMP readbacks matched byte for byte. The restored frames matched the initial frames. Local captures in build/ab/ use cpp and script prefixes, optional gui suffix and indices 0, 1, 2. SHA-256 values for both paths follow.

- 0 `66a84b6bf98e0c805367a5368c4e79f9314598df0c423413556bad91ce7d0772`
- 1 `3325a7f2151c456cacbeb09680bc67dc72214b802bdd4f91b5690daf503834d1`
- gui0 `24505e06df5d1158650994460fe8411dadcf8c5878f863ae9dc7caae875a18c8`
- gui1 `d32f61cb2316894f565d3776edba8fcf1a3679c8f0e4f94ed991084f1f5ba3ca`

The extra diagnostic copy frame omitted normal frame setup and reported VUIDs 01198 and 09600 on both paths. Debug physics shader metadata also produced 08737. For a separate normal-loop validation run we removed the diagnostic copy and substituted Release physics SPIR-V in a local Debug install. With synchronization validation enabled, build/ab/validation.log records same=1 at all three extents (unchanged graph identity), zero VUIDs and zero synchronization hazards. This clean result applies to that configuration only.

**Historical pilot evidence**


- The original structural check at `7716f467` used `test/engine/headless/script_pipeline_pilot_test`
  to compile the shipped script's graph and `ComplexRenderGraphBuilder`'s graph and
  compare pass names and declared access roles pass by pass, then record three
  headless frames of the script graph. `RenderGraph::GetPassSummaries()` exists for
  exactly this comparison.
- The facade's red lines are checked by the declaration shipped to tooling: no
  barrier, descriptor-set, frame-lifecycle or present-access entry point exists to
  type against, and the shipped pipeline script is strictly type-checked.
- `luau_analyze_pipeline_scripts` runs the engine's analyzer (strict mode) over the
  shipped pipeline scripts with the engine and facade declarations on every native
  test run.
