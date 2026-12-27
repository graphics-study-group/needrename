# Browser (WebGPU / Emscripten) Build Instructions

Emscripten builds each WebGPU example as a web page. The install bundle
includes the pages, assets and a local HTTP server.

## Dependencies

| Dependency | Provisioning | Purpose |
| --- | --- | --- |
| **emsdk** 6.0.13 with the `emdawnwebgpu` port | https://emscripten.org (`emsdk install 6.0.13 && emsdk activate 6.0.13`) | wasm toolchain; the WebGPU port supplies `webgpu/webgpu.h` and `emdawnwebgpu.js` |
| **Ninja** | on `PATH` or named by `CMAKE_MAKE_PROGRAM` | generator used by the `emscripten` preset |
| **Tint** | automatic, see below | native host SPIR-V to WGSL converter used by the shader bake |
| **Host `shader_baker`** | built by the `host-tools` preset, which the one-command build runs first | prepares shader assets on the host |
| Python + `.venv` | as for the Windows build | reflection parser |
| A Chromium browser with WebGPU | Edge or Chrome, hardware acceleration on | runs the page |
| Node.js 22+ | https://nodejs.org | native `fetch` and `WebSocket` used by the CDP capture helper |

Set `EMSDK` or `EMSDK_ROOT` to the activated emsdk checkout. The browser uses
`emdawnwebgpu`. The host uses Tint to convert SPIR-V to WGSL.

### Tint discovery

CMake checks the following locations in order.

1. The executable named by `SHADER_WGSL_CONVERTER`.
2. The Dawn installation under `DAWN_ROOT` or `Dawn_DIR`.
3. The cached Dawn package in `build/_deps/dawn/<version>/release`.
4. The pinned Dawn Release archive, extracting Tint into `build/_deps/tint/<version>`.

See [WebGPU dependencies](webgpu_dependencies.md) for custom Dawn revisions.

## One-command build

```powershell
pwsh tools/web/build_web.ps1
```

The script builds the host tools and browser pages, then installs the bundle
in `dist/emscripten`. Use `-Emsdk <path>` to select an SDK and `-Serve` to
start the server after installation.

```powershell
pwsh tools/web/build_web.ps1 -Serve
```

### Manual build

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

The `build/emscripten/bin` directory contains an HTML page, JavaScript and Wasm
for each example. The physics, editor and external resource examples also
preload staged assets and baked shaders from a per-page `.data` file.

`script_pcall_smoke.html` checks Luau error recovery. A successful run displays
`Luau recovered and returned 42`.

## Install and serve

Run `cmake --install build/emscripten` after building the pages. The resulting
`dist/emscripten` directory is relocatable. Serve it over HTTP to load Wasm
and asset files.

```powershell
dist\emscripten\serve.cmd
```

The server opens `http://127.0.0.1:8098/`. It accepts `--port N`, `--no-open`
and a page name. On Linux and macOS, use `./serve.sh` with Python 3.

You can also use Python's HTTP server.

```powershell
.venv\Scripts\python.exe -m http.server 8098 --bind 127.0.0.1 --directory dist/emscripten
```

### URL options

| Switch | Meaning |
| --- | --- |
| `?frames=N` | Run the physics or editor example for N frames. |
| `?warmup=N` | Run N physics steps before presentation. |
| `?cam=N` | Shift the physics example camera by N units. |
| `?joints=1` | Check a mixed hinge and fixed joint chain in the physics example. |

The joint check reports constraint error, motion and the shader storage budget.
A failed check returns a nonzero exit code.

```text
joint smoke: frames 120, hinge radius error 0.00002 m, hinge tip error 0.00001 m, fixed offset error 0.00000 m, link travelled 1.6972 m
joint smoke: storage audit PASS, 40 shaders, widest 16 of 16 buffers (accumulate_contact_velocity.comp.iface.json), per-color kernels 11/11 buffers
joint smoke: PASS (joints held yes, chain moved yes, storage budget yes)
```

## Page layout

`engine_configure_browser_example` uses [the engine shell](../../tools/web/shell.html).
Its canvas fills the viewport. SDL tracks viewport size and pixel density, and
the renderer resizes the presentation surface and window-relative targets.
`webgpu_clear_example` uses a fixed-size surface in the default Emscripten shell.

## Error handling

[The browser build](../../cmake/EmscriptenBuild.cmake) enables native Wasm exceptions
(`-fwasm-exceptions`) and Asyncify (`-sASYNCIFY`, `-sASYNCIFY_STACK_SIZE=2097152`)
for all pages. The pinned emsdk emits an expected compatibility warning when
linking these options together.

Browser loop registration unwinds the caller's stack. Keep frame state alive
through the callbacks. The [editor example](../../example/editor_run_game_example/main.cpp)
captures a shared `RunState` by value.

Fatal startup and frame errors stop the loop and write a critical message to the
developer console. The engine shell also displays the message with the
`engine halt: ` prefix. Press Escape to dismiss the overlay.

## Capture and verify

Use `tools/dsh/cdp_shot.mjs` to capture the canvas and console after a
specified delay. The physics example logs a motion probe every 60 frames.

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

## Runtime constraints

- Edge on Windows with D3D12 reports 16 storage buffers and 8 storage textures
  per shader stage, 4 bind groups and 1024 compute invocations per workgroup.
  Bind a writable storage buffer once per dispatch.
- The editor stores project edits in memory for the current page session.
- The editor scales its initial render target with the viewport. The physics
  and external resource examples resize their targets with the window.
- Asyncify lets synchronous engine waits yield to the browser for WebGPU callbacks.
