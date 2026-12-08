needrename - browser build bundle
================================

This directory is a self-contained WebGPU build: every .html page loads its .js,
.wasm and (when it preloads content) .data siblings from this directory, and the
data root lives inside each .data file. Nothing here needs the source checkout.

Serve it
--------

A page fetches its wasm and data files, so open it over HTTP, not as a file://
URL. Use the helper in this directory:

    Windows:  serve.cmd
    POSIX:    ./serve.sh

It serves http://127.0.0.1:8098/ and opens the default browser. Options:

    serve.cmd --port 9000        another port
    serve.cmd --no-open          start the server only
    serve.cmd physics_rigid_body_example.html    open that page

Then pick a page from the listing (or open its URL directly).

Pages
-----

    physics_rigid_body_example.html          GPU rigid-body simulation
    editor_run_game_example.html             editor plus a running game
    external_resource_loading_example.html   resource loading from the data root
    webgpu_clear_example.html                minimal WebGPU clear

The first three fill the browser window with the engine's picture and follow the
window when it is resized. Their log goes to the developer console, and a failure
the page cannot report otherwise is shown over the picture (Escape dismisses it).
webgpu_clear_example keeps the default Emscripten page: it configures a
fixed-size surface and has no window to resize.

URL switches (physics and editor examples)
------------------------------------------

    ?frames=N    run N frames and stop
    ?warmup=N    (physics) step the solver N times before the first frame
    ?cam=N       (physics) shift the camera by N units
    ?joints=1    (physics) run the joint smoke instead of the stack

Requirements
------------

A Chromium browser with WebGPU enabled (Edge or Chrome, hardware acceleration
on). The editor's project is an in-memory filesystem: edits do not survive a
refresh.
