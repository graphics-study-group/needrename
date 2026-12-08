include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/DxcPin.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/VerifiedDownload.cmake")

# Resolves the DirectXShaderCompiler release Dawn's D3D12 backend loads at
# runtime.
#
# An explicit `DXC_ROOT` always wins and must be a complete official release
# layout: a wrong path is an error rather than a request to download another DXC
# version. Only an unspecified root provisions the pinned archive, which is
# downloaded once into `build/_deps/dxc/<version>/downloads`, unpacked into the
# sibling `release` prefix, verified, and reused by later configures.

# The download cache: build/_deps/dxc/<version>/downloads.
function(engine_dxc_download_dir out_var)
    set(${out_var}
        "${CMAKE_SOURCE_DIR}/build/_deps/dxc/${ENGINE_DXC_PIN_VERSION}/downloads"
        PARENT_SCOPE)
endfunction()

# The prefix a pinned provision lands in: build/_deps/dxc/<version>/release.
function(engine_dxc_managed_prefix out_var)
    set(${out_var}
        "${CMAKE_SOURCE_DIR}/build/_deps/dxc/${ENGINE_DXC_PIN_VERSION}/release"
        PARENT_SCOPE)
endfunction()

# The runtime files a prefix lacks, empty when it is a complete release layout.
function(_dxc_missing_runtime prefix out_var)
    engine_dxc_pin_runtime_files(_names)
    set(_missing)
    foreach(_name IN LISTS _names)
        if (NOT EXISTS "${prefix}/bin/x64/${_name}")
            list(APPEND _missing "${_name}")
        endif()
    endforeach()
    set(${out_var} "${_missing}" PARENT_SCOPE)
endfunction()

# engine_dxc_fetch_pinned(<destination> <out_var>)
#
# Ensures a complete pinned release exists at <destination>. A prefix without the
# completion marker is rebuilt from scratch, so an interrupted unpack is never
# reused.
function(engine_dxc_fetch_pinned destination out_var)
    if (EXISTS "${destination}/.dxc-complete")
        _dxc_missing_runtime("${destination}" _missing)
        if (NOT _missing)
            set(${out_var} "${destination}" PARENT_SCOPE)
            return()
        endif()
        list(JOIN _missing ", " _missing_text)
        message(WARNING
            "The pinned DXC release at ${destination} lost ${_missing_text}; re-provisioning it.")
    endif()

    engine_dxc_download_dir(_download_dir)
    set(_archive "${_download_dir}/${ENGINE_DXC_PIN_ASSET}")
    engine_download_verified_file("${ENGINE_DXC_PIN_URL}" "${ENGINE_DXC_PIN_SHA256}"
        "${_archive}" "DXC ${ENGINE_DXC_PIN_VERSION}")

    # The archive keeps the release layout at its root, so the runtime directory
    # lands at <destination>/bin/x64.
    file(REMOVE_RECURSE "${destination}")
    file(MAKE_DIRECTORY "${destination}")
    file(ARCHIVE_EXTRACT INPUT "${_archive}" DESTINATION "${destination}"
        PATTERNS "${ENGINE_DXC_PIN_EXTRACT_PATTERN}")
    _dxc_missing_runtime("${destination}" _missing)
    if (_missing)
        file(REMOVE_RECURSE "${destination}")
        list(JOIN _missing ", " _missing_text)
        message(FATAL_ERROR
            "The pinned DXC archive ${ENGINE_DXC_PIN_ASSET} has no bin/x64: ${_missing_text}. "
            "Update ENGINE_DXC_PIN_EXTRACT_PATTERN in cmake/DxcPin.cmake if the layout changed.")
    endif()
    file(WRITE "${destination}/.dxc-complete" "${ENGINE_DXC_PIN_VERSION}\n")
    file(REMOVE "${_archive}")
    set(${out_var} "${destination}" PARENT_SCOPE)
endfunction()

# engine_dxc_resolve(<out_var>)
#
# Resolves the DXC release root and leaves it in the returned variable and in the
# `DXC_ROOT` cache entry.
function(engine_dxc_resolve out_var)
    set(_doc "Extracted DirectXShaderCompiler release; leave empty to download the pinned release")
    set(DXC_ROOT "" CACHE PATH "${_doc}")
    engine_dxc_managed_prefix(_managed)
    set(_explicit "${DXC_ROOT}")
    if (DXC_ROOT AND DXC_MANAGED_ROOT AND DXC_ROOT STREQUAL DXC_MANAGED_ROOT)
        set(_explicit "")
    endif()
    if (NOT _explicit AND DEFINED ENV{DXC_ROOT})
        set(_explicit "$ENV{DXC_ROOT}")
        set(DXC_ROOT "${_explicit}" CACHE PATH "${_doc}" FORCE)
    endif()

    if (_explicit)
        # Report and use forward slashes even when the cache or environment names
        # the release with Windows separators.
        file(TO_CMAKE_PATH "${_explicit}" _explicit)
        _dxc_missing_runtime("${_explicit}" _missing)
        if (EXISTS "${_explicit}/dxcompiler.dll")
            message(FATAL_ERROR
                "DXC_ROOT '${_explicit}' names the bin/x64 directory; it must name the release "
                "root whose bin/x64 holds dxcompiler.dll and dxil.dll. Leave DXC_ROOT unset to "
                "download the pinned release.")
        elseif (_missing)
            list(JOIN _missing ", " _missing_text)
            message(FATAL_ERROR
                "DXC_ROOT '${_explicit}' is missing bin/x64 files: ${_missing_text}. "
                "Extract an official DirectXShaderCompiler release and set DXC_ROOT to its root "
                "directory, or leave DXC_ROOT unset to download the pinned release.")
        endif()
        message(STATUS "DXC runtime: ${_explicit}/bin/x64 (DXC_ROOT)")
        set(${out_var} "${_explicit}" PARENT_SCOPE)
        return()
    endif()

    engine_dxc_fetch_pinned("${_managed}" _prefix)
    set(DXC_ROOT "${_prefix}" CACHE PATH "${_doc}" FORCE)
    set(DXC_MANAGED_ROOT "${_prefix}" CACHE INTERNAL
        "DXC release provisioned by DxcPrebuilt.cmake" FORCE)
    message(STATUS "DXC runtime: ${_prefix}/bin/x64 (pinned ${ENGINE_DXC_PIN_VERSION})")
    set(${out_var} "${_prefix}" PARENT_SCOPE)
endfunction()
