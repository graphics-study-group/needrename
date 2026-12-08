include_guard(GLOBAL)

# The pinned DirectXShaderCompiler release read by every desktop WebGPU build.
#
# Dawn's D3D12 backend loads the DXC compiler and DXIL signer at runtime, so each
# desktop WebGPU executable needs an official release beside it. The release is
# pinned by fixed asset ID and SHA-256, exactly like the Dawn archives: a version
# bump is one edit here, and DXC upgrades stay separate, testable changes.

set(ENGINE_DXC_PIN_VERSION "v1.10.2611")
set(ENGINE_DXC_PIN_ASSET "dxc_2026_11_26.zip")

# The asset ID selects the same archive as the release page and supports ranged
# downloads, like the Dawn asset pins.
set(ENGINE_DXC_PIN_URL
    "https://api.github.com/repos/microsoft/DirectXShaderCompiler/releases/assets/814053732")
set(ENGINE_DXC_PIN_SHA256
    "c3a3a2ae487b80907671eb2b141749a875fe316f50de228d1bf20eb96374f113")

# The archive stores the official release layout at its root. Only the runtime
# directory Dawn loads is unpacked: the ARM64 and x86 trees, headers, and import
# libraries stay in the archive.
set(ENGINE_DXC_PIN_EXTRACT_PATTERN "bin/x64/*")

# The runtime files every desktop WebGPU executable must carry beside it. Both
# live in the release's `bin/x64` directory.
function(engine_dxc_pin_runtime_files out_var)
    set(${out_var} dxcompiler.dll dxil.dll PARENT_SCOPE)
endfunction()
