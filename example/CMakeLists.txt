# The page a browser example is wrapped in. It owns the layout - the canvas fills the viewport, so
# the page looks like a window the browser frames - and the status line and overlay the generated
# module reports through. See docs/build_instructions/browser_webgpu.md.
set(ENGINE_BROWSER_SHELL_FILE "${CMAKE_SOURCE_DIR}/tools/web/shell.html")

function(engine_configure_browser_shell target)
    if (NOT EMSCRIPTEN)
        return()
    endif()

    target_link_options(${target} PRIVATE "SHELL:--shell-file \"${ENGINE_BROWSER_SHELL_FILE}\"")
    # The page is assembled at link time from the shell's text, which the command line alone does not
    # make a dependency: editing the shell has to re-link the page rather than leave the old one.
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${ENGINE_BROWSER_SHELL_FILE}")
endfunction()

function(engine_configure_browser_example target)
    if (NOT EMSCRIPTEN)
        return()
    endif()

    set_target_properties(${target} PROPERTIES SUFFIX ".html")
    engine_configure_browser_shell(${target})
    target_link_options(${target} PRIVATE
        "SHELL:--preload-file ${ASSETS_DIR}@/assets"
        "SHELL:--preload-file ${PROJECTS_DIR}@/projects"
        "SHELL:--preload-file ${ENGINE_DATA_STAGE_DIR}/builtin_assets@/builtin_assets"
        "SHELL:--preload-file ${ENGINE_DATA_STAGE_DIR}/spirv@/spirv"
        "SHELL:-sEXPORTED_RUNTIME_METHODS=FS"
    )
    add_dependencies(${target} runtime_data_stage)
endfunction()

add_subdirectory(external_resource_loading_example)
if (ENGINE_BUILD_APPS)
    add_subdirectory(physics_rigid_body_example)
    add_subdirectory(editor_run_game_example)
endif()
if (ENGINE_RHI_BACKEND_WEBGPU)
    add_subdirectory(webgpu_clear_example)
endif()

if (EMSCRIPTEN)
    # Exercise VM exceptions independently of WebGPU support and project data.
    add_executable(script_pcall_smoke script_pcall_smoke.cpp)
    target_link_libraries(script_pcall_smoke PRIVATE EngineScript)
    set_target_properties(script_pcall_smoke PROPERTIES SUFFIX ".html")
    engine_configure_browser_shell(script_pcall_smoke)
endif()
