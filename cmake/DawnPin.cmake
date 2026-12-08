include_guard(GLOBAL)

# The pinned Dawn release read by every Dawn consumer.
#
# The desktop WebGPU dependency download and the browser build's native Tint
# provisioning both resolve their version, archive URLs and hashes from here, so
# a version bump is one edit. Dawn upgrades are still separate, testable changes:
# the tag, the revisioned archive names and the SHA-256 hashes move together.

set(ENGINE_DAWN_PIN_VERSION "v20261105.214757")
set(ENGINE_DAWN_PIN_REVISION "dfc836b2dea35488fd0488302b27cd47f0ffcec1")

# Fixed GitHub asset IDs select the same revisioned archives as the release page;
# the API endpoint also supports reliable ranged downloads.
set(ENGINE_DAWN_PIN_RELEASE_URL
    "https://api.github.com/repos/google/dawn/releases/assets/716405383")
set(ENGINE_DAWN_PIN_RELEASE_SHA256
    "de26b4ec845662e1e2d2d6053e570f2442eb8b1cbcb0ac4ac35c6a44f366dec5")
set(ENGINE_DAWN_PIN_DEBUG_URL
    "https://api.github.com/repos/google/dawn/releases/assets/716405237")
set(ENGINE_DAWN_PIN_DEBUG_SHA256
    "273a560689041392cda5b2ad574b22758ef0862db312d100e7d070e3d005ba9d")

# The download URL of one configuration's pinned archive (debug|release).
function(engine_dawn_pin_url config out_var)
    if (config STREQUAL "debug")
        set(${out_var} "${ENGINE_DAWN_PIN_DEBUG_URL}" PARENT_SCOPE)
    else()
        set(${out_var} "${ENGINE_DAWN_PIN_RELEASE_URL}" PARENT_SCOPE)
    endif()
endfunction()

# The SHA-256 of one configuration's pinned archive (debug|release).
function(engine_dawn_pin_sha256 config out_var)
    if (config STREQUAL "debug")
        set(${out_var} "${ENGINE_DAWN_PIN_DEBUG_SHA256}" PARENT_SCOPE)
    else()
        set(${out_var} "${ENGINE_DAWN_PIN_RELEASE_SHA256}" PARENT_SCOPE)
    endif()
endfunction()

# The top-level directory the upstream archive extracts to, for one
# configuration (debug|release). The archive contains exactly one such prefix.
function(engine_dawn_pin_archive_prefix config out_var)
    if (config STREQUAL "debug")
        set(_title Debug)
    else()
        set(_title Release)
    endif()
    set(${out_var}
        "Dawn-${ENGINE_DAWN_PIN_REVISION}-windows-latest-${_title}" PARENT_SCOPE)
endfunction()
