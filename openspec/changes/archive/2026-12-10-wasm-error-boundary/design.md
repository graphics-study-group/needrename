## Context

Three facts shape the approach (motivation is in `proposal.md`):

- **Flag wiring today.** Exception and Asyncify flags live per-page: `engine_configure_browser_example()` (example/CMakeLists.txt:24-33) carries `-fexceptions`, `-sNO_DISABLE_EXCEPTION_CATCHING=1`, and `-sASYNCIFY` for the three engine examples; `webgpu_clear_example` carries its own `-sASYNCIFY` (example/webgpu_clear_example/CMakeLists.txt:15). Under `EMSCRIPTEN` the engine builds as static libraries (`BUILD_SHARED_LIBS` off, CMakeLists.txt:89-91), so page-level compile flags never reach engine translation units; only link flags matter, and only on pages that opt in.
- **Toolchain semantics at the pinned version.** emcc 6.0.13: `-fexceptions` selects JavaScript-based EH and `-fwasm-exceptions` selects native wasm EH (`tools/cmdline.py` in the emsdk checkout); the default is catching disabled, throw halts. `-fwasm-exceptions` also switches `SUPPORT_LONGJMP` to wasm mode coherently. The installed toolchain is emcc 6.0.13 — the version this change pins.
- **The browser frame boundary.** The shared loop helper (example/common/ExampleSupport.h:42-70) registers the frame callback via `emscripten_set_main_loop_arg(..., simulate_infinite_loop=true)`; frame callbacks run on fresh JS stacks outside `main()`'s dynamic extent, so the examples' top-level catches (editor main.cpp:144, external_resource main.cpp:33 — physics has none) only ever see startup errors. The shell already has an overlay reporter (`ShowInLog`, tools/web/shell.html:94) and a `window.onerror` net (shell.html:122); engine logging stays on the developer console by design (browser_webgpu.md:141).

## Goals / Non-Goals

**Goals:**

- Exception-mode and Asyncify become properties of the Emscripten build itself, declared once, impossible for a page target to forget or contradict.
- The emsdk version becomes a verified build input, not an ambient `latest`.
- Any exception that escapes the frame loop or startup becomes a deliberate, reported halt — the browser twin of the desktop "fail with a diagnostic, not a crash" contract.

**Non-Goals:**

- No change to desktop builds: every new flag and behavior is `$<$<PLATFORM_ID:Emscripten>>`-scoped.
- No migration of engine code off exceptions; throw/catch density in the wasm-bound core (asset preconditions, import recovery, JSON fallback) stays as-is.
- No Lua/Luau error-mechanism decision: the new boundary is deliberately shaped as the single plug point a future VM's error translation will call into.
- No installed-SDK browser consumption path: today's browser build is in-tree pages; ambient flags do not follow an installed engine export.
- No retry/resume semantics at the boundary: a deliberate halt is terminal.

## Decisions

### D1: Flags are global under EMSCRIPTEN, not interface-propagated

`cmake/EmscriptenBuild.cmake`, included from the root `CMakeLists.txt` above the first `add_subdirectory` that defines targets (`third_party`), gains:

- `add_compile_options($<$<AND:$<PLATFORM_ID:Emscripten>,$<COMPILE_LANGUAGE:CXX>>:-fwasm-exceptions>)` — every C++ TU in the tree (engine modules, vendored imgui/fastgltf/tinyobjloader/tinyxml2, examples, apps) compiles in wasm-EH mode. The `COMPILE_LANGUAGE:CXX` guard keeps C translation units (libktx, ports) unaffected. Header-only libraries (nlohmann, vma, stb, glm) inherit their host TU's flags.
- `add_link_options(...)` — every Emscripten executable (engine pages and non-engine pages alike) links `-fwasm-exceptions`, `-sASYNCIFY` and `-sASYNCIFY_STACK_SIZE=2097152`. Each option is its own `$<$<PLATFORM_ID:Emscripten>:...>` expression rather than one semicolon-joined expression: a `;` inside a generator expression's output text is a list separator to CMake's argument parsing, so the joined form reaches the linker as mangled flag fragments (`$<1:-fwasm-exceptions`, lone `-sASYNCIFY`, `-sASYNCIFY_STACK_SIZE=2097152>`).

The per-page declarations are deleted: the helper's `-fexceptions`, `-sNO_DISABLE_EXCEPTION_CATCHING=1`, `-sASYNCIFY`, and the stack size (example/CMakeLists.txt:24-33 shrink to shell/preload/data concerns), and webgpu_clear's local `-sASYNCIFY` (its explanatory comment moves to the root declaration).

*Why above `third_party` rather than beside the diagnostics block:* `add_compile_options` and `add_link_options` are directory properties that reach only targets created after them, and the root file adds `third_party` — every vendored target, plus the in-tree `AnnoRefl` — before the diagnostics block. Declared there, those targets would keep the catching-disabled default and then link into the same page: a mode mismatch, which is the one thing wasm-EH does not tolerate. Declaring the flags above the first target-defining `add_subdirectory` is what makes the enumeration-proof claim above true.

*Why global scope over interface-target propagation:* wasm-EH is a compile-time mode — every C++ TU must agree, including vendored targets the engine interface never reaches, and non-engine pages like webgpu_clear that link no engine target at all. A root-scoped declaration is enumeration-proof: it cannot miss a target anyone adds later. The alternative (an `EngineDepErrorHandling`-style INTERFACE linked PRIVATE by engine modules and INTERFACE by the aggregate) covers engine consumers only and leaves vendored and engine-free targets to per-target memory — the same opt-in failure pattern this change exists to remove.

*Why global is safe here:* the browser preset builds only pages; every executable in an Emscripten configure is a page that either runs engine startup (which blocks on the device request and needs Asyncify) or performs its own device request (webgpu_clear today). No Emscripten target exists that would pay for Asyncify or EH mode without needing it. The host-tools tree is a separate native configure and is untouched by the generator expressions.

### D2: wasm-EH now, not JS-EH first

Replace JS-EH (`-fexceptions -sNO_DISABLE_EXCEPTION_CATCHING=1`) with `-fwasm-exceptions` in the same move that centralizes the flags.

*Why:* JS-EH pays per call edge (every potentially-propagating call becomes a JS `invoke_` trampoline — happy-path cost across the whole call graph, plus double-digit page-size growth); wasm-EH pays per try site and stays dormant until a throw. Every browser that can run this engine's WebGPU backend already supports the wasm EH proposal, so compatibility is decided by the WebGPU requirement, not by EH. Migrating JS-EH → wasm-EH later would repeat the validation round; since D1 makes the flag a single string either way, going directly removes a known-worse intermediate state.

*Why not no-EH:* the wasm-bound core throws pervasively (`AssetRef::as/cas` preconditions, import loaders, `nlohmann` usage); removing exceptions is an engine-wide error-model rewrite for a size-only benefit.

*Fallback:* if verification fails (see Risks), the single link+compile string reverts to `-fexceptions -sNO_DISABLE_EXCEPTION_CATCHING=1`; centralization and the boundary are unaffected — the fallback is a one-line, one-place change.

### D3: The boundary lives in the shared loop helper, not in each example

`ExampleSupport.h`'s Emscripten branch wraps the frame invocation: on catch → `SDL_LogCritical` with `what()` → guarded call to the shell hook → `emscripten_cancel_main_loop()` → return without invoking the finish callback (finish is for normal completion; a halt is terminal). The non-Emscripten branch is unchanged — desktop keeps its own `main()`-level catches.

*Why the run's state is owned by the page:* registering the loop ends by throwing the browser's `unwind` sentinel, and under native wasm exception handling that sentinel runs the destructors of every frame it passes through — `main`'s included. Measured on a minimal page, a local object is destroyed at registration under wasm-EH and left untouched under JS-EH: the difference is that wasm-EH is executing the C++ lifetime rules, and JS-EH was skipping them. A loop that captured the caller's locals by reference therefore calls into destroyed objects on every later frame. The editor example did exactly that — its `MainClass` died with the frame, the render system with it, and the page aborted in `emmalloc` before the first frame ran. The helper's contract is therefore: the registration leaves the caller's frame, and the callbacks own what they use — the editor's `RunState` is a heap object the callbacks capture by value, so it outlives the frame that started the run.

Startup parity: the same report-and-halt helper is used by the examples' startup paths. The editor and external-resource examples keep their existing catches but route the reporting through the helper (console + overlay); the physics example gains the startup catch it lacks. On desktop the helper degenerates to the existing contract: critical log, non-zero exit.

### D4: Halt reporting uses a named, guarded shell hook

The engine shell gains a small function (reusing `ShowInLog`): the C++ boundary calls it with the halt message, guarded for existence so pages with a different or default shell (webgpu_clear uses Emscripten's default shell) degrade to console-only reporting without the call failing. The existing `window.onerror` listener stays as the last line of defense for anything that still escapes. The per-frame log stream keeps going to the developer console — the overlay remains reserved for failure reports, preserving the documented shell design.

*Why a dedicated hook over riding the stderr route:* the engine log deliberately stays off the overlay (browser_webgpu.md:141 — a line per frame cannot cover the picture). Routing stderr to the overlay would either flood it or require log-level string filtering in JS; a named hook is explicit, testable by calling it from the JS console, and keeps both channels (console for the CDP capture harness, overlay for the person looking at the page).

### D5: Version pin as a configure-time gate

A cache variable (default `6.0.13`) holds the required version; an Emscripten configure compares `EMSCRIPTEN_VERSION` exactly and fails with a `FATAL_ERROR` diagnostic naming the installed version, the pinned version, and the override variable — the same pattern the project already uses to reject unsupported option combinations, and it lives with the other Emscripten settings in `cmake/EmscriptenBuild.cmake` rather than in the root file. Setting the override variable is the sanctioned upgrade path: a deliberate bump is one cache value plus a doc edit, verified by the same gate. `browser_webgpu.md` replaces `emsdk install latest` with the pinned version.

## Risks / Trade-offs

- **[Asyncify × wasm-EH interaction]** Measured at the pin: the toolchain warns that the two are incompatible, and the warning is accurate about one specific interaction. The suspension itself is not the problem — a wait that suspends inside a try region, resumes and then throws through behaves identically in both modes. What differs is the `unwind` sentinel the page throws to leave `main`: under wasm-EH the destructors of the frames it crosses run. → Mitigation: the run's loop state is owned by the page (D3), which is the correct lifetime under either mode. The JS-EH fallback stays a one-place change if a future emsdk makes the combination fail harder than this.
- **[Blanket compile flag reaches vendored targets]** All vendored C++ now compiles in wasm-EH mode even where no throw exists. → Mitigation: mode-consistent compilation is exactly what wasm-EH requires (mixing modes is the failure, not uniformity); C targets are excluded by the language guard; libc++/libc++abi are compiled into the final link under the same mode by the toolchain itself.
- **[Page size grows vs exceptions-disabled]** wasm-EH is far smaller than the JS-EH it replaces but larger than the disabled default. → Mitigation: the verification pass records before/after sizes for the physics page so the trade is measured, not folklore.
- **[Uncaught-exception surface changes in JS]** With wasm-EH, an exception reaching JS surfaces as a `WebAssembly.Exception` rather than a JS `Error`; the shell's `window.onerror` net still fires but the message text differs. → Mitigation: the D3 boundary is the contract that nothing reaches JS; the net is defense-in-depth, not the reporting path.
- **[Simulate-infinite-loop interaction with deliberate halt]** Cancelling the main loop from within the callback while `simulate_infinite_loop` is set must leave the page in a stable halted state. → Mitigation: the boundary proof (forced frame-time throw) explicitly checks that no further callbacks fire and the overlay remains interactable (Escape dismisses).

## Migration Plan

Order matters for risk, not for function — each step leaves the tree buildable:

1. Pin (D5) and centralize flags (D1/D2) — the tree now builds pages on wasm-EH with ambient flags; per-page flag deletions are part of this step so no page carries contradictory mode flags.
2. Boundary (D3/D4) — loop helper catch, shell hook, startup routing.
3. Verification gates in risk order (full build on the pin, catch-revival proof, boundary proof, page matrix + joints smoke, size numbers, desktop regression).
4. Documentation (pin commands, error-handling note).

Rollback is per-concern: the flag string (JS-EH fallback) is independent of the boundary work; the pin gate and the boundary are independently revertible. Desktop is never at risk because nothing non-Emscripten changes.

## Verification record

- **Joint gate (task 2.3), pinned emsdk 6.0.13.** `em++` warns at link time that `ASYNCIFY=1` is not
  compatible with `-fwasm-exceptions` ("Parts of the program that mix ASYNCIFY and exceptions will not
  compile"). The warning is unconditional — `emcc.py` emits it whenever both settings are on, without
  inspecting the program — so it is not evidence that this tree mixes the two badly, and the link
  succeeds. The first look at the pages was taken from a stale served bundle (a
  leftover `serve.py` held port 8098 and answered from `dist/emscripten`), so it is void. Re-measured
  against the tree's own `build/emscripten` output on a clean port, the gate failed on the editor page and
  passed everywhere else:

  - physics: `frame 60 ... moved 2.222 m` through `frame 300 ... 2.286 m`, run ends normally;
  - editor: `Entering main loop` followed by `Render system deconstructed` and
    `Aborted(Assertion failed: debug_region_is_consistent(prevRegion), emmalloc.c:903, emmalloc_free)`
    before the first frame — its `main` locals' destructors had run;
  - external-resource and `webgpu_clear`: unaffected.

- **Mechanism, measured on minimal pages (`build/probe/`, four flag combinations).**
  `emscripten_set_main_loop_arg(..., simulate_infinite_loop=true)` ends with `throw 'unwind'`
  (`libeventloop.js:524`), which the JS boundary treats as a normal return (`libcore.js:2091`). A local
  object with a destructor is destroyed at that point under wasm-EH and left untouched under JS-EH: both
  modes leave `main`, but only wasm-EH runs the C++ cleanup pads. The second probe — an Asyncify suspension
  *inside* a try region, resumed, thrown through and caught — behaves identically in both modes, so the
  suspension path the risk register originally worried about is fine; the sentinel is the only difference.

- **Resolution (task 2.4): the run's loop state is owned by the page.** The editor example's loop-visible
  objects moved into a heap `RunState` that both callbacks capture by value, and `RunExampleLoop` now
  documents the contract. Re-measured on wasm-EH: the editor page runs its 150 frames and unloads cleanly
  (the picture shows hierarchy, scene/game view and project browser), the physics page's probe advances
  (`frame 180 ... moved 2.224 m`) and its 200 frames finish, the external-resource page imports and
  presents, and `webgpu_clear` presents 30 frames. The JS-EH fallback was measured working as well
  (editor 150 frames, physics 200 frames, clear 30) and stays available as a one-place change, but the
  tree ships the wasm-EH form.

- **Halt hook (task 3.1).** On the built physics page, `typeof ReportHalt` is `"function"`; calling it from
  the console sets the overlay to `engine halt: probe from the console`, and a synthetic Escape keydown
  empties it again — the overlay's existing dismiss interaction still decides.

- **Boundary proofs (tasks 3.2, 3.3), dev-only forced throws.** A throw at frame 2 of the physics page
  produced `ERROR: forced frame failure for the boundary check` on the console, `engine halt: forced frame
  failure for the boundary check` on the overlay, no probe line in 20 s (frames stopped), no finish-callback
  line (a halt is terminal) and no abort. A throw at the top of `RunExample` in each of the three engine
  examples produced the critical line and the `engine halt:` overlay line and stopped before any frame —
  the physics example included, which had no startup catch before this change. The temporary throws were
  removed and the pages rebuilt afterwards.

- **Catch revival (task 4.1).** A two-primitive glTF whose second primitive has no `NORMAL` attribute
  imported on the browser with `Skipping primitive 1 in mesh two_primitives: Primitive missing NORMAL
  attribute.`, completed the import (64 ms), loaded the prefab, and kept the page alive — the engine's
  skip-and-continue recovery runs on wasm.

- **Page matrix (task 4.2).** physics `?frames=300` ends normally with the probe advancing
  (`frame 300 ... moved 2.268 m`); `?joints=1` ends with
  `joint smoke: PASS (joints held yes, chain moved yes, storage budget yes)` and
  `storage audit PASS, 39 shaders, widest 16 of 16 buffers`; the editor runs its frames and unloads; the
  external-resource page imports and presents; `webgpu_clear` presents 30 frames. Resize: the canvas
  follows the viewport on all three engine pages and no page aborts. The editor keeps the documented
  limitation — its graph is built at the opening size, so a resize stretches the picture and WebGPU
  reports the mismatched scissor per frame — which this change does not touch.

- **Size record (task 4.3).** Physics page, Debug (`-g` dominates both numbers):
  before this change (JS-EH) `.wasm` 116,899,367 B + `.js` 629,502 B = 117,528,869 B; after (wasm-EH)
  `.wasm` 119,663,829 B + `.js` 617,386 B = 120,281,215 B — `.wasm` +2.36 %, `.js` −1.92 %, total
  +2.34 %. The "smaller and faster" expectation behind D2 does not hold for a Debug build; the
  measurement is recorded rather than assumed, and a release comparison would be needed to settle it.

- **Placement (re-measured after moving the settings out of the root file).** The pin and the flags
  live in `cmake/EmscriptenBuild.cmake`, included from the root above the first target-defining
  `add_subdirectory`. After the move: `build.ninja` still renders
  `-fwasm-exceptions -sASYNCIFY -sASYNCIFY_STACK_SIZE=2097152` on every page, 132/132 engine TUs carry
  `-fwasm-exceptions`, a configure against the wrong pin still fails with the diagnostic (now attributed
  to the new file), the editor page runs 90 frames and unloads, the physics page's probe advances, and
  `ReportHalt` still drives the overlay and Escape.

- **Desktop regression (task 4.4).** `cmake --preset msvc` + `cmake --build --preset msvc-debug`
  succeed, `ctest --preset msvc-debug` reports 100 % of 89 tests passed (2 disabled), and no generated
  desktop project carries `-fwasm-exceptions`, `-sASYNCIFY` or `-sNO_DISABLE_EXCEPTION_CATCHING`
  (0 matches across `build/msvc/**/*.vcxproj`). The build needed the session's duplicated
  `NO_PROXY`/`no_proxy` (and the other proxy pairs) reduced to one spelling each: MSBuild's CL task
  throws `MSB6001` on a case-insensitive Hashtable collision, which is an environment problem, not
  this change's.