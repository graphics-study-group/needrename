# Browser (WebGPU / Emscripten) Build Instructions

The browser build compiles the engine's WebGPU backend and its apps to wasm with Emscripten. It
produces a page per executable (`.html` + `.js` + `.wasm`, plus `.data` when assets are preloaded),
not a program. One command builds everything, one command installs a self-contained bundle, and the
bundle's own `serve.cmd` opens it.

## Dependencies

| Dependency | Provisioning | Purpose |
| --- | --- | --- |
| **emsdk** 6.0.13 with the `emdawnwebgpu` port | https://emscripten.org (`emsdk install 6.0.13 && emsdk activate 6.0.13`) | wasm toolchain; the WebGPU port supplies `webgpu/webgpu.h` and `emdawnwebgpu.js` |
| **Ninja** | on `PATH` or named by `CMAKE_MAKE_PROGRAM` | generator used by the `emscripten` preset |
| **Tint** | automatic, see below | native host SPIR-V to WGSL converter used by the shader bake |
| **Host `shader_baker`** | built by the `host-tools` preset, which the one-command build runs first | a cross build cannot build or run the baker for its own target |
| Python + `.venv` | as for the Windows build | reflection parser |
| A Chromium browser with WebGPU | Edge or Chrome, hardware acceleration on | runs the page |
| Node.js 22+ | https://nodejs.org | native `fetch` and `WebSocket` used by the CDP capture helper |

`EMSDK` (or `EMSDK_ROOT`) must name the activated emsdk checkout. The browser build links no Dawn
and no wgpu-native; `emdawnwebgpu` supplies its WebGPU implementation, and the shader bake uses the
native host `tint` executable.

### Tint is resolved for you

A browser build needs native Tint for the shader bake. CMake finds it without any environment
variable, in this order:

1. `SHADER_WGSL_CONVERTER`, when set explicitly;
2. a Dawn prefix named by `DAWN_ROOT` or `Dawn_DIR` (single-package, or a dual `debug/` + `release/`
   layout whose `release/bin/tint` is used);
3. the pinned Dawn Release package a desktop WebGPU configure already downloaded into
   `build/_deps/dawn/<version>/release`;
4. otherwise the pinned Dawn Release archive (the same revision, URL and SHA-256 the desktop flow
   uses) is downloaded once and only `bin/tint` is extracted into `build/_deps/tint/<version>`.

Step 3 means a machine that has configured `webgpu-desktop` needs no download at all. Use
[webgpu_dependencies.md](webgpu_dependencies.md) only when you want to point the build at a
different Dawn revision.

## One-command build

```powershell
pwsh tools/web/build_web.ps1
```

That configures and builds the native host tools, configures and builds the browser pages, and
installs the bundle into `dist/emscripten`. `-Serve` starts the bundle's server as soon as the
install finishes:

```powershell
pwsh tools/web/build_web.ps1 -Serve
```

The script needs `EMSDK` set (or `-Emsdk <path>`), Ninja on `PATH`, and the checkout's `.venv`.

The same flow by hand:

```powershell
# Native host tools, once per their source change
cmake --preset host-tools
cmake --build --preset host-tools

# Browser pages
cmake --preset emscripten
cmake --build --preset emscripten

# Installable bundle
cmake --install build/emscripten
```

Artifacts are built in `build/emscripten/bin`: `physics_rigid_body_example.html`,
`editor_run_game_example.html`, `external_resource_loading_example.html`, and
`webgpu_clear_example.html`. The first three preload assets and each has a `.data` file alongside
its `.js` and `.wasm` files.

The staged data root (`build/emscripten/bin/share/needrename`) is what `--preload-file` reads for
`builtin_assets` and the baked `spirv` tree; every page that preloads it depends on the staging
target, so a clean parallel build needs no manual staging command. Shader outputs are per-source
custom commands: adding a GLSL file under `engine/Physics/shader/` is picked up by the next
configure, and editing one source or shared include rebuilds exactly its outputs.

## Install and serve

`cmake --install build/emscripten` assembles a relocatable bundle in `dist/emscripten` (the preset's
install prefix). It contains every built page with its `.js`, `.wasm` and `.data` siblings, plus
`serve.cmd`, `serve.sh`, `serve.py` and `README.txt`. The data root is inside each page's `.data`
file, so there is no separate `share/` tree and nothing points back at the checkout: copy the
directory anywhere.

A page loads its `.data` and `.wasm` over HTTP, so serve the directory rather than opening the file:

```powershell
dist\emscripten\serve.cmd
```

That serves `http://127.0.0.1:8098/`, prints every page's URL, and opens the default browser.
Options: `--port N`, `--no-open`, and an optional page name (`serve.cmd physics_rigid_body_example.html`).
On Linux/macOS use `./serve.sh`, which needs only `python3`.

Any static server works as well:

```powershell
.venv\Scripts\python.exe -m http.server 8098 --bind 127.0.0.1 --directory dist/emscripten
```

`physics_rigid_body_example` and `editor_run_game_example` read the URL:

| Switch | Meaning |
| --- | --- |
| `?frames=N` | run N frames and stop (the physics example runs until the page closes otherwise) |
| `?warmup=N` | (physics example) step the solver N times before the first presented frame |
| `?cam=N` | (physics example) shift the camera by N units; a capture that reflects it is a fresh capture |
| `?joints=1` | (physics example) run the joint smoke instead of the stack: a mixed fixed-and-hinge fixture that reports a numerical verdict |

A physics page logs `physics example: frame N, probe z ..., moved ... m` every 60 frames; that line is
the evidence that the simulation is advancing, independently of what the picture looks like.

The joint smoke (`?joints=1`) is the browser's joint-correctness path. It builds a static anchor with a
two-link hinge pendulum and one body fixed to its tip — both joint types are present, so the solver
runs its per-color kernels in the fixed-then-hinge order — and at the end of the run reports:

```text
joint smoke: frames 120, hinge radius error 0.00002 m, hinge tip error 0.00001 m, fixed offset error 0.00000 m, link travelled 1.6972 m
joint smoke: storage audit PASS, 40 shaders, widest 16 of 16 buffers (accumulate_contact_velocity.comp.iface.json), per-color kernels 11/11 buffers
joint smoke: PASS (joints held yes, chain moved yes, storage budget yes)
```

The first line is the constraint error the joints exist to hold plus the motion that makes the
measurement meaningful. The second walks the baked interface descriptions in `spirv/` and checks every
physics shader against the browser's 16-storage-buffer budget, and that both per-color joint kernels
were found. The last line is the verdict, and the page exits non-zero on a failure.

## Page layout

Every page built through `engine_configure_browser_example` is wrapped in `tools/web/shell.html`
instead of Emscripten's default shell. The canvas is fixed to the viewport and sized by CSS, so the
picture fills the browser and a resize of the browser is a resize of the picture, with no page chrome
around it. The shell shows the module's download/run status until it starts, and shows uncaught
failures and the engine's own deliberate halts over the picture where Escape dismisses them; the
engine's own log - SDL_Log writes every level to stderr on this target - stays in the developer
console, where the capture harness reads it and where a line per frame cannot cover the picture.

The canvas is not a window that a window manager resizes. SDL keeps the drawing buffer in step with
the CSS box - on a viewport resize and on a device-pixel-ratio change, which is what browser zoom is -
and the WebGPU present provider reports the surface out of date when the canvas no longer matches the
extent it was configured for. The render system then recreates the present target and the resizable
render targets at the new size, which is the path a desktop window resize takes. `webgpu_clear_example`
keeps the default Emscripten page: it configures one fixed-size surface itself and has no window to
resize.

## Error handling

Exception support and Asyncify are properties of the browser build, not of a page.
`cmake/EmscriptenBuild.cmake`, included from the root `CMakeLists.txt`, compiles every C++
translation unit with native wasm exception handling (`-fwasm-exceptions`) and links every
Emscripten executable with `-fwasm-exceptions`, `-sASYNCIFY` and
`-sASYNCIFY_STACK_SIZE=2097152`. A page target must not declare its own exception or Asyncify
flags: the declarations in that file sit above the first subdirectory that defines targets, so
every target - engine, vendored, or engine-free - compiles and links in the same mode, and a page
that declares none still gets working catch behavior and yielding waits.

Every browser link therefore prints
`ASYNCIFY=1 is not compatible with -fwasm-exceptions. Parts of the program that mix ASYNCIFY and
exceptions will not compile.` That warning is expected and comes from the toolchain, not from this
tree: `emcc` emits it whenever both settings are on, without looking at the program. The
combination is kept deliberately, and what the warning is actually about - the `unwind` sentinel
crossing frames - is covered by the loop-state rule below. Do not silence it: if a later emsdk
turns it into an error, `cmake/EmscriptenBuild.cmake` is the single place that switches the mode.

A failure the engine cannot continue past - one that escapes a frame callback, or one during
startup - is reported and then stops the run deliberately: a critical line on the developer console,
the same message on the page overlay prefixed `engine halt: `, and no further frames. The overlay
line is drawn by the shell hook `ReportHalt(message)` in `tools/web/shell.html`; the engine calls it
guarded for existence, so a page with a different shell (Emscripten's default one, as
`webgpu_clear_example` uses) keeps the console report and has nothing to draw. Escape dismisses the
overlay, as it does for uncaught failures.

One consequence matters when writing a page: the browser loop registration leaves the caller's
frame, and native wasm exception handling runs the destructors of the frames it passes through.
Anything a frame callback uses must be owned outside `main` - the editor example keeps it in a heap
`RunState` that the callbacks capture by value - or the callback reads destroyed objects once the
loop starts.

## Capture and verify

A page with a frame loop never "finishes", so `--screenshot` decides badly when to capture. Drive
the DevTools protocol instead; `tools/dsh/cdp_shot.mjs` waits, captures the canvas, and prints the
page's console:

```powershell
# point $edge at your Edge or Chrome executable
$edge = 'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'
$p = Start-Process $edge -ArgumentList @(
    '--headless=new', '--enable-unsafe-webgpu', '--no-sandbox', '--no-first-run',
    '--remote-debugging-port=9223', "--user-data-dir=$PWD\build\emscripten\profile", 'about:blank'
) -PassThru
node tools/dsh/cdp_shot.mjs http://127.0.0.1:9223 "http://127.0.0.1:8098/physics_rigid_body_example.html" shot.png 20000 1280 1000
taskkill /T /F /PID $p.Id
```

The physics example logs a numeric probe every 60 frames (`probe z ... moved ...`); that line is the
evidence that the simulation is advancing, independently of what the picture looks like.

## Target limits this build assumes

Measured on Windows/Edge (D3D12): `maxStorageBuffersPerShaderStage = 16`,
`maxStorageTexturesPerShaderStage = 8`, `maxBindGroups = 4`,
`maxComputeInvocationsPerWorkgroup = 1024`. The physics kernels are shaped to stay inside 16 storage
buffers per stage, and **WebGPU rejects one buffer bound to two storage bindings of a dispatch when
either is writable**; the WebGPU backend rejects that on the desktop validation build too
(`ComputeKernel::DispatchAndRecord`).

## Known limitations

- No automated browser test: `ctest` does not run wasm. Verification is a CDP capture plus the
  page's console.
- The editor's project is a memory filesystem (`/temp_project`): edits and imports do not survive a
  refresh until the project tree is mounted on IDBFS.
- The editor page builds its render graph once, at the size the page opened with, so a browser resize
  stretches its picture the way a desktop window resize does. `physics_rigid_body_example` and
  `external_resource_loading_example` follow the new size: their render targets are resizable.
- `emscripten_sleep` needs Asyncify, which every browser example links; a page whose loop never
  yields never receives the WebGPU callbacks it polls for.
- The bundle is assembled from the pages the tree built; `cmake --install` fails with a diagnostic
  when no page exists yet.
