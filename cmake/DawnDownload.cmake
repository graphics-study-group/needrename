include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/DawnPin.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/VerifiedDownload.cmake")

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
    engine_download_verified_file("${_url}" "${_sha256}" "${archive}" "Dawn ${config}")
endfunction()
