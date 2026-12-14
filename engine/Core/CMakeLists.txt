file(GLOB_RECURSE SOURCE "./*.cpp")
file(GLOB_RECURSE CORE_HEADERS "./*.h")

if(WIN32)
    set(UUID_LIBRARIES rpcrt4)
elseif(EMSCRIPTEN)
    # wasm has neither libuuid nor a system UUID service: guid.cpp generates
    # its own, so nothing has to be linked.
    set(UUID_LIBRARIES "")
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(UUID REQUIRED uuid)
    
    set(UUID_LIBRARIES ${UUID_LIBRARIES} ${UUID_LDFLAGS})
    include_directories(${UUID_INCLUDE_DIRS})
endif()

add_library(EngineCore ${SOURCE})
target_compile_definitions(EngineCore PRIVATE CORE_DLL_EXPORTS)
target_link_libraries(EngineCore
    PUBLIC
    EngineLibHeaderInterface
    AnnoRefl
    EngineDepGlm
    EngineDepSdl
    PRIVATE
    EngineConfigHeader
    ${UUID_LIBRARIES}
)

include(${ANROREFL_PARSER_DIR}/parser.cmake)
filter_files_with_reflection_macros(CORE_HEADERS CORE_REFLECTION_HEADERS)

# Set up include dirs needed for parsing Core headers
set(all_include_dirs)
get_include_directories_for_target(EngineCore all_include_dirs)

add_reflection_parser(
    target_name meta_core
    reflection_search_files "${CORE_REFLECTION_HEADERS}"
    generated_code_dir "${CMAKE_CURRENT_SOURCE_DIR}/__generated__"
    reflection_search_include_dirs "${all_include_dirs}"
)
add_dependencies(EngineCore meta_core)
target_link_libraries(EngineCore PRIVATE meta_core)

# Standalone Core consumers also need SDL without building Framework.
if (NOT EMSCRIPTEN)
    add_custom_command(TARGET EngineCore POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:SDL3::SDL3-shared>
            $<TARGET_FILE_DIR:EngineCore>
        COMMENT "Copying SDL3 to the runtime output directory"
    )
endif()
