###########################################
# Common interface and dependency shims   #
###########################################

# Header files are shared across all engine modules; expose the engine source
# root as a single INTERFACE so every module can include its peers. Installed
# consumers get the same header layout beneath <prefix>/include/needrename.
add_library(EngineLibHeaderInterface INTERFACE)
target_include_directories(EngineLibHeaderInterface INTERFACE
    "$<BUILD_INTERFACE:${ENGINE_SOURCE_DIR}>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/needrename>"
)

# Granular external dependency targets - each DLL links only what it needs.
add_library(EngineDepGlm INTERFACE)
target_link_libraries(EngineDepGlm INTERFACE glm)
target_compile_definitions(EngineDepGlm INTERFACE GLM_FORCE_DEPTH_ZERO_TO_ONE)

add_library(EngineDepJson INTERFACE)
target_link_libraries(EngineDepJson INTERFACE json)

add_library(EngineDepSdl INTERFACE)
target_link_libraries(EngineDepSdl INTERFACE SDL3::SDL3)

if (ENGINE_RHI_BACKEND_VULKAN)
    add_library(EngineDepVulkan INTERFACE)
    target_link_libraries(EngineDepVulkan INTERFACE Vulkan::Vulkan vma glslang)
    target_compile_definitions(EngineDepVulkan INTERFACE VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1)
    if (WIN32 AND NOT MSVC)
        target_compile_definitions(EngineDepVulkan INTERFACE "VULKAN_HPP_STORAGE_API=__declspec(dllimport)")
    else()
        target_compile_definitions(EngineDepVulkan INTERFACE VULKAN_HPP_STORAGE_SHARED=1)
    endif()

    # Consumers of the Rhi DLL import its dynamic dispatch loader.
    add_library(EngineDepVulkanExport INTERFACE)
    target_link_libraries(EngineDepVulkanExport INTERFACE EngineDepVulkan)
endif()

# Modules link this interface instead of naming the selected backend directly.
add_library(EngineDepRhiBackend INTERFACE)
if (ENGINE_RHI_BACKEND_VULKAN)
    target_link_libraries(EngineDepRhiBackend INTERFACE EngineDepVulkan)
else()
    target_link_libraries(EngineDepRhiBackend INTERFACE EngineDepWebgpu)
endif()

add_library(EngineDepImgui INTERFACE)
target_link_libraries(EngineDepImgui INTERFACE imgui)

# The generated configuration header is a private, in-tree header: it carries
# the developer fallback paths of this machine, so it is generated into the
# build tree and never installed or exported to the SDK. Modules that include
# <cmake_config.h> link this target privately.
set(ENGINE_GENERATED_INCLUDE_DIR "${CMAKE_BINARY_DIR}/include")
add_library(EngineConfigHeader INTERFACE)
target_include_directories(EngineConfigHeader INTERFACE ${ENGINE_GENERATED_INCLUDE_DIR})

###########################################
# Module DLLs (in dependency order)       #
###########################################

# Root directory for physics shader SPIR-V artefacts (build tree only).
# Set before add_subdirectory(Physics) so the Physics subdir and the later
# configure_file() call both see it.
set(PHYSICS_SPIRV_ROOT "${CMAKE_BINARY_DIR}/engine/Physics/spirv")

add_subdirectory(Core)
add_subdirectory(Rhi)
add_subdirectory(Asset)
add_subdirectory(Physics)
add_subdirectory(Render)
add_subdirectory(Framework)
add_subdirectory(Script)

###########################################
# Engine aggregate interface              #
###########################################

# Consumers link `Engine` only; it forwards to every module DLL and its headers.
add_library(Engine INTERFACE)
target_link_libraries(Engine
    INTERFACE
    EngineLibHeaderInterface
    EngineDepGlm
    EngineDepJson
    EngineDepSdl
    EngineDepRhiBackend
    EngineDepImgui
    AnnoRefl
    EngineCore
    EngineRhi
    EngineAssetCore
    EnginePhysics
    EngineRender
    EngineFramework
    EngineScript
)

# Tests, examples and apps include <cmake_config.h> for the developer fallback paths, and they
# link `Engine` rather than any one module. Adding the directory itself rather than linking
# EngineConfigHeader keeps the aggregate target exportable: a target the SDK exports may not
# depend on one that is not in the export set, and the directory is build-tree only anyway.
target_include_directories(Engine INTERFACE "$<BUILD_INTERFACE:${ENGINE_GENERATED_INCLUDE_DIR}>")

###########################################
# Build-tree configuration                #
###########################################

# Generated into the build tree: the source tree holds no generated header, and
# installed or exported consumers never see this machine's fallback paths.
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake_config.h.in
    ${ENGINE_GENERATED_INCLUDE_DIR}/cmake_config.h
)

###########################################
# Documentation (gated by ENGINE_BUILD_DOCS) #
###########################################

if (ENGINE_BUILD_DOCS)
    find_package(Doxygen)
endif()
if(ENGINE_BUILD_DOCS AND Doxygen_FOUND)
    set(DOXYGEN_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/docs)
    # Only *.h files contain public interfaces
    set(DOXYGEN_FILE_PATTERNS *.h)
    # Expand reflection and attribute macros
    set(DOXYGEN_MACRO_EXPANSION YES)
    set(DOXYGEN_EXPAND_ONLY_PREDEF YES)
    set(DOXYGEN_PREDEFINED
        "__declspec(x)="
        "__attribute__(x)="
        "REFL_SER_CLASS(...)="
        "REFL_SER_BODY(...)="
        "REFL_SER_BODY_OVERRIDE(...)="
        "REFL_SER_BODY_FINAL(...)="
        "REFL_SER_SIMPLE_STRUCT(...)="
    )
    set(DOXYGEN_EXPAND_AS_DEFINED
        "COPY_ENUM_VALUE"
    )

    doxygen_add_docs(
        engine_doxygen_doc
        ${CMAKE_CURRENT_SOURCE_DIR}/Asset/
        ${CMAKE_CURRENT_SOURCE_DIR}/Core/
        ${CMAKE_CURRENT_SOURCE_DIR}/Framework/
        ${CMAKE_CURRENT_SOURCE_DIR}/Render/
    )
else()
    message("Doxygen need to be installed to generate the doxygen documentation")
endif()


