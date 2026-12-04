include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/DawnPin.cmake")

# Resolves the native SPIR-V to WGSL converter a browser build bakes shaders with.
#
# A browser build links Emscripten's `emdawnwebgpu` port and never the desktop
# Dawn library, but the shader bake still runs the native Tint executable at build
# time. Resolution order:
#
#   1. `SHADER_WGSL_CONVERTER`, the explicit override;
#   2. a prefix named by `DAWN_ROOT` or `Dawn_DIR`, single-package or dual
#      `debug/` + `release/` layout;
#   3. the pinned Dawn Release package a desktop WebGPU configure already
#      downloaded into `build/_deps/dawn/<version>/release`;
#   4. a Tint-only cache extracted from that same pinned Release archive, fetched
#      once when no other converter exists.
#
# Only `bin/tint` is extracted in step 4, so the browser flow never unpacks, links
# or requires the desktop Dawn library. On a machine that has configured the
# desktop WebGPU build, step 3 finds the converter with no download at all.

function(engine_browser_resolve_tint)
    if (SHADER_WGSL_CONVERTER)
        return()
    endif()

    if (CMAKE_HOST_WIN32)
        set(_tint_name tint.exe)
    else()
        set(_tint_name tint)
    endif()

    # 1. A Dawn prefix the caller named. An explicitly named but incomplete prefix
    # is an error: it must not be silently replaced with another Dawn revision.
    set(_prefix "${DAWN_ROOT}")
    if (NOT _prefix)
        set(_prefix "$ENV{DAWN_ROOT}")
    endif()
    if (IS_DIRECTORY "${_prefix}/release")
        set(_prefix "${_prefix}/release")
    elseif (NOT _prefix AND Dawn_DIR)
        get_filename_component(_prefix "${Dawn_DIR}/../../.." ABSOLUTE)
    endif()
    if (_prefix)
        if (EXISTS "${_prefix}/bin/${_tint_name}")
            set(SHADER_WGSL_CONVERTER "${_prefix}/bin/${_tint_name}" CACHE FILEPATH
                "SPIR-V to WGSL converter (Tint)" FORCE)
            message(STATUS "WGSL converter: ${SHADER_WGSL_CONVERTER} (from the Dawn prefix)")
            return()
        endif()
        message(FATAL_ERROR
            "DAWN_ROOT '${_prefix}' has no bin/${_tint_name}. Point DAWN_ROOT at a Dawn prefix "
            "(a single Release package, or one with debug/ and release/), or set "
            "SHADER_WGSL_CONVERTER to the Tint executable explicitly.")
    endif()

    # 2. The pinned Release package a desktop WebGPU configure provisioned.
    set(_managed_release
        "${CMAKE_SOURCE_DIR}/build/_deps/dawn/${ENGINE_DAWN_PIN_VERSION}/release")
    if (EXISTS "${_managed_release}/bin/${_tint_name}")
        set(SHADER_WGSL_CONVERTER "${_managed_release}/bin/${_tint_name}" CACHE FILEPATH
            "SPIR-V to WGSL converter (Tint)" FORCE)
        message(STATUS "WGSL converter: ${SHADER_WGSL_CONVERTER} (pinned Dawn Release package)")
        return()
    endif()

    # 3. A Tint extracted by an earlier browser configure.
    set(_tint_cache "${CMAKE_SOURCE_DIR}/build/_deps/tint/${ENGINE_DAWN_PIN_VERSION}")
    if (EXISTS "${_tint_cache}/bin/${_tint_name}")
        set(SHADER_WGSL_CONVERTER "${_tint_cache}/bin/${_tint_name}" CACHE FILEPATH
            "SPIR-V to WGSL converter (Tint)" FORCE)
        message(STATUS "WGSL converter: ${SHADER_WGSL_CONVERTER} (cached Tint)")
        return()
    endif()

    if (NOT CMAKE_HOST_WIN32)
        message(FATAL_ERROR
            "No SPIR-V to WGSL converter was found. Set DAWN_ROOT to a Dawn prefix containing "
            "bin/${_tint_name}, or set SHADER_WGSL_CONVERTER to the Tint executable explicitly. "
            "Automatic Tint provisioning uses the Windows Dawn archive.")
    endif()

    # 4. Fetch the pinned Release archive and extract only the converter.
    include("${CMAKE_CURRENT_LIST_DIR}/DawnDownload.cmake")
    engine_dawn_download_dir(_download_dir)
    set(_archive "${_download_dir}/Dawn-release.tar.gz")
    engine_dawn_download("release" "${_archive}")

    set(_extract_dir "${_tint_cache}.extracting")
    file(REMOVE_RECURSE "${_extract_dir}")
    file(MAKE_DIRECTORY "${_extract_dir}")
    message(STATUS "Extracting Tint from the pinned Dawn Release archive")
    file(ARCHIVE_EXTRACT INPUT "${_archive}" DESTINATION "${_extract_dir}"
        PATTERNS "*/bin/${_tint_name}")
    file(GLOB_RECURSE _extracted_tints "${_extract_dir}/*/bin/${_tint_name}")
    if (NOT _extracted_tints)
        file(REMOVE_RECURSE "${_extract_dir}")
        message(FATAL_ERROR
            "The pinned Dawn Release archive did not contain bin/${_tint_name}.")
    endif()
    list(GET _extracted_tints 0 _tint_file)
    file(MAKE_DIRECTORY "${_tint_cache}/bin")
    file(COPY "${_tint_file}" DESTINATION "${_tint_cache}/bin")
    file(REMOVE_RECURSE "${_extract_dir}")
    file(REMOVE "${_archive}")

    set(SHADER_WGSL_CONVERTER "${_tint_cache}/bin/${_tint_name}" CACHE FILEPATH
        "SPIR-V to WGSL converter (Tint)" FORCE)
    message(STATUS "WGSL converter: ${SHADER_WGSL_CONVERTER} (fetched from the pinned Dawn release)")
endfunction()
