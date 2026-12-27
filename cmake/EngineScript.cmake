# Embed the checked sources verbatim. Editing a module invalidates configure output.
function(engine_embed_script_modules target)
    set(root "${ENGINE_SOURCE_DIR}/Framework/Script/Luau")
    # Generate both sets from the same ordered contributions.
    set(includes "")
    set(definitions "")
    foreach(module IN ITEMS Core Rhi Asset Physics Render Framework)
        string(TOLOWER "${module}" name)
        if(module STREQUAL "Asset")
            set(name "asset_core")
        endif()
        set(meta "meta_${name}")
        string(APPEND includes "#include <${meta}/${meta}.script.inc>\n")
        target_include_directories(${target} PRIVATE "${ENGINE_SOURCE_DIR}/${module}/__generated__")
        add_dependencies(${target} ${meta}_generation)
        string(APPEND definitions "\"${ENGINE_SOURCE_DIR}/${module}/__generated__/${meta}/${meta}.d.luau\", ")
    endforeach()
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ScriptContributions.inc" CONTENT "@includes@" @ONLY)
    set_property(GLOBAL PROPERTY ENGINE_SCRIPT_DECLARATIONS "${definitions}")
    # Component token names are part of the typed facade. Keep installation in sync.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${root}/Engine.d.luau")
    file(STRINGS "${root}/Engine.d.luau" tokens REGEX "^    [A-Za-z]+Component: ComponentToken<")
    set(component_names "")
    foreach(token IN LISTS tokens)
        string(REGEX MATCH "[A-Za-z]+Component" name "${token}")
        string(APPEND component_names "\"${name}\",")
    endforeach()
    foreach(module IN ITEMS Script ScriptBehaviour Types)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${root}/${module}.luau")
        file(READ "${root}/${module}.luau" ${module}_SOURCE)
    endforeach()
    configure_file("${root}/Modules.h.in" "${CMAKE_CURRENT_BINARY_DIR}/EmbeddedModules.h" @ONLY)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
endfunction()

# Record one ordered declaration set for both the checker and IDE adapters.
function(engine_script_manifest project_assets output)
    set(library "${ENGINE_SOURCE_DIR}/Framework/Script/Luau")
    get_property(definitions GLOBAL PROPERTY ENGINE_SCRIPT_DECLARATIONS)
    file(CONFIGURE OUTPUT "${output}" CONTENT [=[
{
    "roots": {
        "engine://": "@library@",
        "builtin://": "@CMAKE_SOURCE_DIR@/builtin_assets",
        "res://": "@project_assets@"
    },
    "environments": {
        "Game": [@definitions@"@library@/Engine.d.luau", "@library@/ScriptBehaviour.d.luau"],
        "Pipeline": ["@library@/RenderPipeline.d.luau"]
    }
}
]=] @ONLY)
endfunction()
