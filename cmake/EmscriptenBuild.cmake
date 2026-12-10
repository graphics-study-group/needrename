include_guard(GLOBAL)

# Browser build settings shared by every Emscripten target: the pinned toolchain and the
# exception/Asyncify mode. The root CMakeLists includes this above the first subdirectory that
# defines targets, because a compile or link option only reaches targets created after it.

# Exception and Asyncify semantics move with the toolchain, so its version is a verified build
# input. A deliberate upgrade is this cache value plus the doc it names, not an edit per target.
set(ENGINE_EMSDK_VERSION "6.0.13" CACHE STRING "emsdk version the browser build is pinned to")
if (EMSCRIPTEN AND NOT EMSCRIPTEN_VERSION STREQUAL ENGINE_EMSDK_VERSION)
    message(FATAL_ERROR
        "Browser build is pinned to emsdk ${ENGINE_EMSDK_VERSION}, but the active toolchain is "
        "${EMSCRIPTEN_VERSION}. Activate the pin (see docs/build_instructions/browser_webgpu.md), "
        "or pass -DENGINE_EMSDK_VERSION=${EMSCRIPTEN_VERSION} after a deliberate upgrade.")
endif()

# Exception mode and Asyncify belong to the build, not to a page: every C++ translation unit and
# every page link gets them here, so no page can omit them and compile its catches away. The
# language guard keeps C translation units out. The browser leaves `main` by throwing `unwind`,
# and under wasm exceptions that throw runs the destructors of the frames it crosses, so a run's
# loop state has to outlive the frame (see ExampleSupport::RunExampleLoop).
add_compile_options($<$<AND:$<PLATFORM_ID:Emscripten>,$<COMPILE_LANGUAGE:CXX>>:-fwasm-exceptions>)
# One expression per option: CMake splits its arguments on `;` before it expands a generator
# expression, so a combined expression would reach the linker mangled.
add_link_options(
    $<$<PLATFORM_ID:Emscripten>:-fwasm-exceptions>
    $<$<PLATFORM_ID:Emscripten>:-sASYNCIFY>
    $<$<PLATFORM_ID:Emscripten>:-sASYNCIFY_STACK_SIZE=2097152>
)
