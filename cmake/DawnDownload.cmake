include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/DawnPin.cmake")

# Downloads of the pinned Dawn archives, shared by the desktop WebGPU dependency
# provisioning and the browser build's Tint provisioning.
#
# The archive lives in one per-version cache directory, and a present archive is
# reused only after its SHA-256 matches the pin: an interrupted or corrupted
# download can never be mistaken for a complete one.

# The shared download cache: build/_deps/dawn/<version>/downloads.
function(engine_dawn_download_dir out_var)
    set(${out_var}
        "${CMAKE_SOURCE_DIR}/build/_deps/dawn/${ENGINE_DAWN_PIN_VERSION}/downloads"
        PARENT_SCOPE)
endfunction()

# engine_dawn_download(<config> <archive>)
#
# Ensures the pinned archive for <config> (debug|release) exists at <archive>,
# downloading and verifying it when absent or unusable. The caller owns the file
# afterwards and may delete it once extracted.
function(engine_dawn_download config archive)
    engine_dawn_pin_url("${config}" _url)
    engine_dawn_pin_sha256("${config}" _sha256)

    if (EXISTS "${archive}")
        file(SHA256 "${archive}" _actual_sha256)
        if (_actual_sha256 STREQUAL _sha256)
            return()
        endif()
        message(WARNING "Discarding the corrupt Dawn ${config} archive at ${archive}")
        file(REMOVE "${archive}")
    endif()

    get_filename_component(_download_dir "${archive}" DIRECTORY)
    file(MAKE_DIRECTORY "${_download_dir}")
    set(_download "${archive}.download")
    message(STATUS "Downloading Dawn ${config} (${_url})")
    file(REMOVE "${_download}")
    file(DOWNLOAD "${_url}" "${_download}"
        HTTPHEADER "Accept: application/octet-stream"
        EXPECTED_HASH "SHA256=${_sha256}"
        STATUS _download_status
        SHOW_PROGRESS
    )
    list(GET _download_status 0 _download_result)
    if (NOT _download_result EQUAL 0)
        list(GET _download_status 1 _download_error)
        file(REMOVE "${_download}")
        message(FATAL_ERROR "Dawn ${config} download failed: ${_download_error}")
    endif()
    file(RENAME "${_download}" "${archive}")
endfunction()
