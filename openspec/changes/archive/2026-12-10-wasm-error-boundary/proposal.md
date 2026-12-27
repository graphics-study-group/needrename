## Why

The engine's error model is C++ exceptions, but on browser builds its wiring is fragile and incomplete in three separate ways. Exception support is a per-page opt-in: only pages that call `engine_configure_browser_example()` link the legacy JS-based EH flags, so a page that forgets them compiles every catch in the engine to dead code and turns the first `throw` into a page abort. The desktop's top-level catch (the "fail with a diagnostic, not a crash" contract in `example/editor_run_game_example/main.cpp`) is structurally bypassed on the browser, because rAF frame callbacks run on fresh JS stacks outside `main()`'s dynamic extent: a frame-time throw (component init, malformed asset) becomes a frozen page or a white screen. And the toolchain itself is unpinned (`emsdk install latest`), so exception-mode semantics drift with every emsdk update.

## What Changes

- Pin emsdk to **6.0.13** (the current installed version): configure-time exact-match guard with an explicit cache override as the only sanctioned deviation; the browser build doc names the version instead of `latest`.
- Switch browser builds from JS-based exception handling (`-fexceptions -sNO_DISABLE_EXCEPTION_CATCHING=1`) to native **wasm exception handling** (`-fwasm-exceptions`), which is smaller and faster and is supported by every browser that can run the engine's WebGPU backend.
- Make error-handling flags ambient instead of per-page: under `EMSCRIPTEN`, every C++ translation unit compiles with `-fwasm-exceptions` and every executable links `-fwasm-exceptions` plus `-sASYNCIFY` with the documented stack size, declared once in `cmake/EmscriptenBuild.cmake`. Remove the per-page EH and Asyncify declarations; `engine_configure_browser_example()` shrinks to shell/preload/data concerns.
- Add a frame-loop boundary: the browser frame callback catches any escaping exception, logs it critical, reports it on the page overlay, and halts the loop deliberately — restoring on the browser the diagnostic-and-clean-stop contract the desktop already has.
- Add a small named JS hook in the browser shell for deliberate halt reporting (guarded call, degrades to console-only when the hook is absent); the shell's existing `window.onerror` net stays as the last line of defense.
- Route all browser examples' startup-time fatal errors through the same report-and-halt helper (today only some examples catch at all; the physics example has no top-level catch).

Not breaking: desktop builds are untouched (all new flags and boundary behavior are Emscripten-scoped; the startup-helper change aligns all examples on the diagnostic contract the editor example already implements).

## Capabilities

### New Capabilities

- `browser-error-boundary`: how the engine's error handling interfaces with the browser — ambient wasm exception handling and Asyncify in Emscripten builds, containment of any exception that escapes a frame invocation, deliberate halt with overlay reporting, and uniform startup-failure reporting across browser examples.

### Modified Capabilities

- `webgpu-build-tooling`: adds a requirement that browser builds pin the Emscripten toolchain version and verify it at configure time, in the same pinned-and-verified spirit as the existing Dawn and DXC provisioning requirements.

## Impact

- Build configuration: `cmake/EmscriptenBuild.cmake` (new: version guard, global Emscripten flags), `CMakeLists.txt` (one include), `example/CMakeLists.txt`, `example/webgpu_clear_example/CMakeLists.txt`.
- Runtime boundary: `example/common/ExampleSupport.h`, `tools/web/shell.html`, the three engine example `main.cpp` files.
- Documentation: `docs/build_instructions/browser_webgpu.md`.
- Behavior verified as revived: engine recovery paths that are currently page-dependent (partial glTF import recovery in `GltfLoader`, the JSON fallback in `ShaderInterfaceDescription`) function on every browser page.
- Primary risk, realized and resolved: the Asyncify × wasm-EH interaction at the pinned version. Measured, the suspension path is fine and the incompatibility is the `unwind` sentinel the page throws to leave `main` — under wasm-EH it runs the destructors of the frames it crosses, so a run whose loop state lived in `main`'s frame kept calling into destroyed objects. The fix is lifetime ownership, not a different exception mode: the examples' loop state is owned by the page. The JS-EH fallback remains a one-place change if a future emsdk fails harder.
- Out of scope: the Lua/Luau error mechanism (the new boundary is its future plug point), desktop error handling, and any migration of the engine off exceptions.
