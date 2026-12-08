if (NOT ENGINE_RHI_BACKEND_WEBGPU)
    return()
endif()

set(DAWN_ROOT "" CACHE PATH "Dawn prefix, or a directory containing matching debug/release prefixes")
set(SHADER_WGSL_CONVERTER "" CACHE FILEPATH "SPIR-V to WGSL converter (Tint)")
add_library(EngineDepWebgpu INTERFACE)

if (EMSCRIPTEN)
    # Browser builds need only native Tint from a Dawn prefix. They never download
    # or link the desktop Dawn library. Tint resolution also reuses a pinned Dawn
    # Release package a desktop WebGPU configure already provisioned, and falls
    # back to extracting Tint alone from the same pinned archive.
    include(cmake/BrowserTint.cmake)
    engine_browser_resolve_tint()
else()
    find_package(Threads REQUIRED)
    include(cmake/DawnPrebuilt.cmake)
    set(_dawn_prefix "${DAWN_TINT_PREFIX}")
    message(STATUS "Dawn package: ${Dawn_DIR}")
    message(STATUS "Dawn Debug library: ${DAWN_HAS_DEBUG}")
    # Dawn's exported target names Threads::Threads without finding it.
    target_link_libraries(EngineDepWebgpu INTERFACE dawn::webgpu_dawn Threads::Threads)
    # The prebuilt Dawn archives are compiled with /Zi but ship without the PDBs their
    # objects name, so every link that pulls one of those objects reports LNK4099 - about
    # 830 of them per executable, and none of them actionable: there is no PDB to find.
    # The suppression rides along with the dependency instead of going on every link line,
    # so a link that does not reach Dawn still reports a missing PDB of its own.
    target_link_options(EngineDepWebgpu INTERFACE $<$<CXX_COMPILER_ID:MSVC>:/IGNORE:4099>)
endif()

if (NOT SHADER_WGSL_CONVERTER)
    if (CMAKE_HOST_WIN32)
        set(_tint_name tint.exe)
    else()
        set(_tint_name tint)
    endif()
    if (_dawn_prefix AND EXISTS "${_dawn_prefix}/bin/${_tint_name}")
        set(SHADER_WGSL_CONVERTER "${_dawn_prefix}/bin/${_tint_name}" CACHE FILEPATH
            "SPIR-V to WGSL converter (Tint)" FORCE)
    endif()
endif()
if (NOT SHADER_WGSL_CONVERTER)
    message(FATAL_ERROR
        "No SPIR-V to WGSL converter was found. Set DAWN_ROOT to a Dawn prefix containing "
        "bin/tint, or set SHADER_WGSL_CONVERTER to the Tint executable explicitly.")
endif()
message(STATUS "WGSL converter: ${SHADER_WGSL_CONVERTER}")

if (EMSCRIPTEN)
    add_library(WebGPU::WebGPU INTERFACE IMPORTED)
    set_target_properties(WebGPU::WebGPU PROPERTIES
        INTERFACE_COMPILE_OPTIONS "--use-port=emdawnwebgpu"
        INTERFACE_LINK_OPTIONS "--use-port=emdawnwebgpu"
    )
    target_link_libraries(EngineDepWebgpu INTERFACE WebGPU::WebGPU)
    return()
endif()

if (WIN32)
    # Dawn's D3D12 backend loads DXC dynamically. An unset DXC_ROOT provisions the
    # pinned official release; FXC remains in System32 and is located by the
    # runtime code.
    include(cmake/DxcPrebuilt.cmake)
    engine_dxc_resolve(_dxc_root)
    engine_dxc_pin_runtime_files(_dxc_runtime_names)
    set(DXC_RUNTIME_FILES)
    foreach(_name IN LISTS _dxc_runtime_names)
        list(APPEND DXC_RUNTIME_FILES "${_dxc_root}/bin/x64/${_name}")
    endforeach()

    add_custom_target(dawn_dxc_stage
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${DXC_RUNTIME_FILES} "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        COMMENT "Staging Dawn's DXC runtime DLLs"
        VERBATIM
    )
    set_target_properties(dawn_dxc_stage PROPERTIES FOLDER build)
    add_dependencies(EngineDepWebgpu dawn_dxc_stage)
    install(FILES ${DXC_RUNTIME_FILES} DESTINATION bin COMPONENT runtime)
endif()
