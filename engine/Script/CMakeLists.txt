file(GLOB_RECURSE SOURCE "./*.cpp")
file(GLOB_RECURSE HEADER "./*.h")

if (EMSCRIPTEN)
    add_library(EngineScript STATIC ${SOURCE})
else()
    add_library(EngineScript SHARED ${SOURCE})
endif()
target_compile_definitions(EngineScript PRIVATE SCRIPT_DLL_EXPORTS)
target_link_libraries(EngineScript
    PUBLIC
    EngineLibHeaderInterface
    EngineDepGlm
    # ScriptComponent is a Component and its header includes Component.h, so a
    # consumer of this module needs the framework's headers too.
    EngineFramework
    # The pipeline-script kind builds RenderGraph objects and wraps the command table;
    # the GUI overlay pass reaches GUISystem, whose header includes imgui.
    EngineRender
    EngineDepImgui
    PRIVATE
    EngineCore
    # The command table reaches the Rhi seam directly (encoders, compute kernels).
    EngineRhi
    EngineDepRhiBackend
    EngineAssetCore
    EngineDepJson
    # The VM and compiler are implementation details: no public header names a
    # Luau type.
    Luau.VM
    Luau.Compiler
    Luau.Common
)

# --- Reflection: per-DLL registration for Script types ---
include(${ANROREFL_PARSER_DIR}/parser.cmake)
filter_files_with_reflection_macros(HEADER SCRIPT_REFLECTION_HEADERS)

# Only the include roots the reflected headers actually reach. Walking the whole
# link interface would also hand libclang the render stack's vendored glm copy
# (libktx ships one), which conflicts with the tree's own glm in one parse.
set(script_include_dirs)
foreach(dep IN ITEMS EngineLibHeaderInterface AnnoRefl EngineDepGlm EngineDepJson EngineDepSdl)
    get_include_directories_for_target(${dep} script_include_dirs)
endforeach()

add_reflection_parser(
    target_name meta_script
    reflection_search_files "${SCRIPT_REFLECTION_HEADERS}"
    generated_code_dir "${CMAKE_CURRENT_SOURCE_DIR}/__generated__"
    reflection_search_include_dirs "${script_include_dirs}"
    parent_projects meta_core_generation meta_rhi_generation meta_asset_core_generation
                     meta_physics_generation meta_render_generation meta_framework_generation
)
add_dependencies(EngineScript meta_script)
target_link_libraries(EngineScript PRIVATE meta_script)

# Hand-written Luau definitions shipped beside the generated ones: the script
# runtime's base class and facade. They are data, not generated code, and live
# with the module that must stay in step with them.
set(SCRIPT_LUAU_DEFINITIONS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/luau")
