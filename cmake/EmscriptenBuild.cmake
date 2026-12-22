include_guard(GLOBAL)

# Shared browser toolchain, Wasm exceptions and Asyncify settings.

set(ENGINE_EMSDK_VERSION "6.0.13" CACHE STRING "emsdk version the browser build is pinned to")
if (EMSCRIPTEN AND NOT EMSCRIPTEN_VERSION STREQUAL ENGINE_EMSDK_VERSION)
    message(FATAL_ERROR
        "Browser build is pinned to emsdk ${ENGINE_EMSDK_VERSION}, but the active toolchain is "
        "${EMSCRIPTEN_VERSION}. Activate the pin (see docs/build_instructions/browser_webgpu.md), "
        "or pass -DENGINE_EMSDK_VERSION=${EMSCRIPTEN_VERSION} after a deliberate upgrade.")
endif()

# Apply the same exception mode to the engine, dependencies and pages.
add_compile_options($<$<AND:$<PLATFORM_ID:Emscripten>,$<COMPILE_LANGUAGE:CXX>>:-fwasm-exceptions>)
add_link_options(
    $<$<PLATFORM_ID:Emscripten>:-fwasm-exceptions>
    $<$<PLATFORM_ID:Emscripten>:-sASYNCIFY>
    $<$<PLATFORM_ID:Emscripten>:-sASYNCIFY_STACK_SIZE=2097152>
)
