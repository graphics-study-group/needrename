include_guard(GLOBAL)

# SHA-256-verified archive downloads shared by every pinned dependency.
#
# The archive lives in the caller's cache directory, and a present archive is
# reused only after its hash matches the pin: an interrupted or corrupted
# download can never be mistaken for a complete one. Downloads land in a
# temporary `.download` sibling first, so an aborted configure leaves no file
# that a later run would accept.

# engine_download_verified_file(<url> <sha256> <archive> <label>)
#
# Ensures the pinned archive exists at <archive>. <label> names the artifact in
# status and error messages, for example "Dawn release" or "DXC v1.10.2611".
# The caller owns the file afterwards and may delete it once extracted.
function(engine_download_verified_file url sha256 archive label)
    if (EXISTS "${archive}")
        file(SHA256 "${archive}" _actual_sha256)
        if (_actual_sha256 STREQUAL sha256)
            return()
        endif()
        message(WARNING "Discarding the corrupt ${label} archive at ${archive}")
        file(REMOVE "${archive}")
    endif()

    get_filename_component(_download_dir "${archive}" DIRECTORY)
    file(MAKE_DIRECTORY "${_download_dir}")
    set(_download "${archive}.download")
    message(STATUS "Downloading ${label} (${url})")
    file(REMOVE "${_download}")
    file(DOWNLOAD "${url}" "${_download}"
        HTTPHEADER "Accept: application/octet-stream"
        EXPECTED_HASH "SHA256=${sha256}"
        STATUS _download_status
        SHOW_PROGRESS
    )
    list(GET _download_status 0 _download_result)
    if (NOT _download_result EQUAL 0)
        list(GET _download_status 1 _download_error)
        file(REMOVE "${_download}")
        message(FATAL_ERROR "${label} download failed: ${_download_error}")
    endif()
    file(RENAME "${_download}" "${archive}")
endfunction()
