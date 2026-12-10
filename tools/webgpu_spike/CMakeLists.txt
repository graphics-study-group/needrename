# Spike harness for the WebGPU backend (task group 1 of `rhi-webgpu-backend`).
#
# One source, two shapes:
#   * desktop: a headless executable linked against Dawn through its official
#     CMake package — the validation environment;
#   * browser: an Emscripten page that renders into a canvas — the product
#     environment.
#
# It is opt-in (ENGINE_BUILD_WEBGPU_SPIKE) because it is a measurement harness,
# not a product target, and it deliberately depends on nothing else in the
# engine: it is the smallest thing that proves the standard WebGPU C interface
# works in both shapes.

if (NOT ENGINE_RHI_BACKEND_WEBGPU)
    message(FATAL_ERROR "tools/webgpu_spike requires ENGINE_RHI_BACKEND=webgpu.")
endif()

add_executable(webgpu_spike main.cpp)
target_link_libraries(webgpu_spike PRIVATE EngineDepWebgpu)
set_target_properties(webgpu_spike PROPERTIES FOLDER tools)

if (EMSCRIPTEN)
    # A browser page: the module, its JavaScript glue and a shell that owns the canvas. Asyncify
    # and the exception mode come from cmake/EmscriptenBuild.cmake.
    set_target_properties(webgpu_spike PROPERTIES
        SUFFIX ".html"
        LINK_FLAGS "-sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576"
    )
    target_link_options(webgpu_spike PRIVATE
        "SHELL:-sALLOW_MEMORY_GROWTH=1"
        "SHELL:-sENVIRONMENT=web"
        "SHELL:--shell-file ${CMAKE_CURRENT_SOURCE_DIR}/shell.html"
    )
endif()
# The desktop shape links Dawn's static webgpu_dawn library: there is no
# WebGPU DLL to copy next to the executable.
