## Context

`add-render-graph-scripting` shipped the default pipeline twice: the C++ builder as
the frame every host got, and a scripted port behind `LevelAsset::m_pipeline_script`.
That change deliberately deferred the deletion, because the port had only been
proven structurally in a headless test. This change pays the debt: the script becomes
the default, the C++ builder goes, and the places that used to build a graph now load
one.

The defaults that matter, in order of precedence, stay the same: a level's pipeline
script wins; otherwise the host installs the engine default. What changes is that the
engine default is now also a script asset, so there is one implementation of the
frame rather than two.

## Decisions

### D1. The default is an asset, not a C++ class

The alternative — keep a C++ default and drop only the *loading* of the script — keeps
the duplication that motivated the pilot. As an asset the default is imported,
persisted, versioned and inspected like every other asset; it can be opened in the
editor, type-checked by `luau-analyze`, and overridden per level by pointing at a
different `ScriptAsset`.

The cost is a runtime dependency: a host must have the script runtime initialized and
the builtin assets loaded before it can install a frame. That was already true for any
level that named a pipeline script; this change makes it true for the default. The
requirement is documented where hosts install (`MainClass::InstallDefaultPipeline`)
and in `docs/render_pipeline_scripts.md`, and failing it is a critical log plus no
graph, not a crash (D5).

### D2. Direct installation in Framework

The first version registered a process-global pipeline factory to avoid a reverse link. The revised EngineScript provides execution independently. Framework owns the pipeline builder and calls it directly with its managed ScriptSystem, renderer, active camera query, optional GUI and a single set of build options. Remove `SetPipelineScriptFactory`, static factory storage and duplicate option translation. Keep the installed graph and present handle unchanged until asset loading, script execution and compilation all succeed.

Framework initializes the VM after host reflection registration. Applications still mount builtin assets and choose when to install a graph. No application calls static VM APIs. If a build fails, discard candidate callbacks while the VM is live.

### D3. `MainClass` decides the skip field and the colour plumbing, the host states the overlay

The diagnostic skip bits are already framework state (`SetDiagnosticSkip`), so
`InstallPipelineScript` fills them itself. The clear colour is genuinely per-host (the
physics app takes it from its `CreateInfo`), so it is a host setter, called before the
project loads so a level's own pipeline sees it too.

The GUI overlay is a host statement, not a query: a `GUISystem` existing does not mean
the host prepares an ImGui frame and has a backend to draw it with — a windowed test
that never calls `CreateBackend` owns a GUI system it cannot draw with, and deriving
the flag from `gui != nullptr` gave it a GUI pass that hung the frame loop. So
`SetPipelineGuiOverlay(bool)` records what the host will actually do, and the physics
app sets it from the same condition it creates the backend under, before the project
loads (a level's pipeline must see it too).


### D4. One owner for the installed graph

`PhysicsApp` used to hold its own `unique_ptr<RenderGraph>` while `MainClass` held the
one a level installed. The app then rendered *its* graph and ignored the level's,
which meant a level with a pipeline script produced a null graph and a crash in the
readback path. With the default installed through `MainClass`, the app reads
`GetRenderGraph()` / `GetFinalColorAttachmentId()` instead, so a level's choice
actually renders. The app releases its own dependent resources and borrowed views before Framework shutdown. MainClass drains GPU work, destroys its installed graph and then stops managed systems. The world releases scene components before ScriptSystem closes. The editor releases any separately owned graph before requesting shutdown.

### D5. No silent fallback when nothing is installed

`MainClass::RunOneFrame` dereferenced the graph unconditionally, so "no graph" was a
crash. With the builder gone, "the install failed" becomes a plausible state (missing
builtin mount, VM not initialized, script error), and a crash hides which one. The
frame loop now logs one critical line naming the fix and skips frames; the install
functions already report their own reason at critical level.

### D6. The equivalence oracle is captured, not kept

The only independent reference for "the script's graph is the default graph" was the
C++ builder, so deleting it deletes the oracle. The pass structure it produced — pass
names and declared access roles, including the graph's synthetic source pass — is
recorded in `default_pipeline_test` as expected data, captured from the builder while
both existed. That keeps the regression value (a script change that alters topology
fails the test) without keeping a second implementation. The test additionally covers
what the oracle never did: the builtin asset registering in the builtin mount, the
diagnostic-skip and GUI-overlay options changing the structure as documented, and the
level-selection precedence.

### D7. The asset's source stays readable, so the analyzer reads the sidecar

`ScriptAsset` stores its source as an archive extra-data sidecar, named by the asset
path and the slot index (`default_pipeline.0.luau`). The `.luau` file therefore stays
text, diffable and type-checkable; `luau_analyze_pipeline_scripts` points at the
sidecar and the export/staging rules carry both files unchanged.

## Risks

- **A host that never installs a pipeline renders nothing.** Mitigated by the critical
  log in the frame loop and by every in-repo host installing the default. This is the
  intended failure mode: an explicitly installed frame beats a hidden fallback.
- **The golden pass structure can drift from the script for legitimate reasons.** A
  change that adds a pass must update the expected data, exactly as it would have had
  to update the C++ builder before.
- **Page/browser runs** gain a VM dependency for the default frame. The browser preset
  already builds and links the script module for the pcall smoke, so this is a
  code-size/startup cost, not a new port.

## Verification

- `cmake --build --preset msvc-debug`, `ctest --preset msvc-debug`: the full suite,
  including the new `default_pipeline_test` and the migrated `script_pipeline_test`
  (facade twin) and `luau_analyze_pipeline_scripts`.
- The default pipeline records three headless frames and presents them (the same
  path `RunOneFrame` uses), so a graph the compiler rejects fails the test.
- `msvc-release` build and suite, for the option-plumbing path at optimization.
- Windowed verification is pending. Use the shared acceptance record in `add-render-graph-scripting/design.md` at the migrated revision, with C++ captures from `7716f467`. Check the visual comparison, pass checklist and resize validation there and reference that evidence here before closing task 6.4. Preserve the record with its change after archive.

## Coordinated verification (cf421389)

MSVC Debug and Release each passed 100/100 enabled tests, including script_pipeline_test, default_pipeline_test, windowed input and project loading, Luau analysis, graph retirement and headless presentation. gpu_sum_by_key_bench and xpbd_contact_friction_test were disabled in both presets. The full suites preceded the final relocation of SDL staging to Core, verified separately with a fresh standalone build. Emscripten linked successfully with the existing ASYNCIFY and Wasm exceptions compatibility warning. Linux was outside this pass.

See the [shared windowed acceptance record](../add-render-graph-scripting/design.md#verification-notes) for the C++ baseline comparison, capture hashes, validation diagnostics and clean resize configuration.
