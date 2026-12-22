file(GLOB_RECURSE SOURCE "./*.cpp")
file(GLOB_RECURSE HEADER "./*.h")

if (EMSCRIPTEN)
    add_library(EngineScript STATIC ${SOURCE})
else()
    add_library(EngineScript SHARED ${SOURCE})
endif()
# All bindings share the VM allocator and runtime state.
if(WIN32 AND NOT EMSCRIPTEN)
    target_compile_definitions(Luau.VM PRIVATE "LUA_API=extern __declspec(dllexport)")
endif()
target_compile_definitions(EngineScript PRIVATE SCRIPT_DLL_EXPORTS)
target_link_libraries(EngineScript
    PUBLIC
    EngineLibHeaderInterface
    EngineDepGlm
    EngineAssetCore
    EngineCore
    AnnoRefl
    PRIVATE
    EngineDepJson
    EngineDepSdl
    Luau.VM
    Luau.Compiler
    Luau.Common
)

include(${ANROREFL_PARSER_DIR}/parser.cmake)
filter_files_with_reflection_macros(HEADER SCRIPT_REFLECTION_HEADERS)

# Limit reflection to the include roots that provide the engine GLM types.
set(script_include_dirs)
foreach(dep IN ITEMS EngineLibHeaderInterface AnnoRefl EngineDepGlm EngineDepJson EngineDepSdl)
    get_include_directories_for_target(${dep} script_include_dirs)
endforeach()

add_reflection_parser(
    target_name meta_script
    reflection_search_files "${SCRIPT_REFLECTION_HEADERS}"
    generated_code_dir "${CMAKE_CURRENT_SOURCE_DIR}/__generated__"
    reflection_search_include_dirs "${script_include_dirs}"
    parent_projects meta_core_generation meta_asset_core_generation
)
add_dependencies(EngineScript meta_script)
target_link_libraries(EngineScript PRIVATE meta_script)

set(SCRIPT_LUAU_DEFINITIONS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/luau")
