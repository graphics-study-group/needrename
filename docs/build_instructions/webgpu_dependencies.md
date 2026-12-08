# WebGPU Native Dependencies (Dawn, Tint, and DXC)

Desktop Windows WebGPU provisions Dawn and DXC automatically. Browser builds need native Tint for
the shader bake, and CMake provisions it automatically from the same pinned Dawn release. CMake
never searches `PATH` or arbitrary SDK directories. For the complete environment matrix, see
[environment_variables.md](environment_variables.md).

## Known-good versions

| Dependency | Version | Purpose |
| --- | --- | --- |
| [Dawn / Tint](https://github.com/google/dawn/releases/tag/v20261105.214757) | `v20261105.214757`, revision `dfc836b2dea35488fd0488302b27cd47f0ffcec1` | Desktop WebGPU implementation and build-time SPIR-V to WGSL conversion |
| [DirectX Shader Compiler](https://github.com/microsoft/DirectXShaderCompiler/releases/tag/v1.10.2611) | `v1.10.2611`, archive `dxc_2026_11_26.zip` | Runtime HLSL-to-DXIL compilation for Dawn's D3D12 backend |

Dawn and DXC upgrades are separate, testable changes: the tags, archive names, and SHA-256 hashes
are pinned in `cmake/DawnPin.cmake` and `cmake/DxcPin.cmake`. The official release archives are
best-effort binaries, so CMake verifies every downloaded archive before extraction.

## Automatic desktop Dawn setup (Windows MSVC)

Leave `DAWN_ROOT` and `Dawn_DIR` unset. The desktop configure downloads the matching Debug and
Release archives into:

```text
build\_deps\dawn\v20261105.214757\
    debug\
    release\
```

The first download is approximately 444 MB. Completed prefixes are reused by later configures and
build trees; incomplete downloads are never accepted. Debug targets link the Debug library, Release
targets link the Release library, and RelWithDebInfo/MinSizeRel map to Release. Tint comes from the
Release prefix. No manual installation or environment variable is needed for Dawn in this flow.
The official Debug archive contains a Debug library but no PDB files, so MSVC can emit `LNK4099`
for Dawn's own missing symbols; engine targets still use the normal Debug runtime and debug info.

Automatic provisioning currently covers only native Windows MSVC. Other platforms must provide a
matching package through `DAWN_ROOT` or `Dawn_DIR`. Emscripten never downloads or links desktop Dawn:
it provisions only the converter, as described under [Tint for browser builds](#tint-for-browser-builds).

## Optional manual Dawn layouts

A dual-config `DAWN_ROOT` contains matching packages from the same revision:

```text
C:\build_tools\dawn\
    debug\
        include\webgpu\webgpu.h
        lib\webgpu_dawn.lib
        lib\cmake\Dawn\DawnConfig.cmake
    release\
        include\webgpu\webgpu.h
        lib\webgpu_dawn.lib
        lib\cmake\Dawn\DawnConfig.cmake
        bin\tint.exe
```

The original single-package Release layout remains supported:

```text
C:\build_tools\dawn\
    include\webgpu\webgpu.h
    lib\webgpu_dawn.lib
    lib\cmake\Dawn\DawnConfig.cmake
    bin\tint.exe
```

With a Release-only package, Debug engine targets use the Release MSVC runtime for compatibility.
A dual-config package uses the normal Debug and Release runtimes instead. An explicitly invalid
`DAWN_ROOT` is an error; CMake does not silently replace it with another Dawn version.

For a nonstandard package location, set `Dawn_DIR` to the directory containing `DawnConfig.cmake`.
It takes precedence over `DAWN_ROOT`. `SHADER_WGSL_CONVERTER` can independently name Tint.

## Tint for browser builds

The browser target uses Emscripten's `emdawnwebgpu` port, but shader baking still needs native host
Tint. No manual setup is required; a browser configure resolves the converter in this order:

1. `SHADER_WGSL_CONVERTER`, the explicit override;
2. a prefix named by `DAWN_ROOT` or `Dawn_DIR`, either manual layout above (a dual layout uses its
   `release/bin/tint`);
3. the pinned Dawn Release package a desktop WebGPU configure already downloaded into
   `build/_deps/dawn/<version>/release` — no download at all;
4. otherwise the same pinned Release archive the desktop flow uses is downloaded once into
   `build/_deps/dawn/<version>/downloads`, and only `bin/tint` is extracted into
   `build/_deps/tint/<version>/bin`.

The browser configure still never resolves or links the desktop Dawn library: step 4 unpacks the
converter alone. An explicitly configured `DAWN_ROOT` that has no `bin/tint` is an error rather than
a request to substitute another Dawn revision.

```powershell
# Optional: use a specific Tint instead of the automatic one
cmake --preset emscripten -DSHADER_WGSL_CONVERTER="C:/build_tools/dawn/release/bin/tint.exe"
```

The explicit override above persists in the build tree's cache: later `cmake --build` commands reuse
it without repeating the argument.

## Automatic DXC setup (Windows desktop WebGPU)

Leave `DXC_ROOT` unset. The configure downloads the pinned DirectXShaderCompiler release once,
verifies its SHA-256, and unpacks only the `bin/x64` runtime into:

```text
build\_deps\dxc\v1.10.2611\
    downloads\          (transient; the verified archive is removed after unpacking)
    release\
        bin\x64\dxcompiler.dll
        bin\x64\dxil.dll
        bin\x64\dxc.exe
        bin\x64\dxv.exe
```

The first download is approximately 33 MB and leaves about 26 MB on disk. The ARM64 and x86 trees,
headers, and import libraries the archive also contains are not unpacked. A completed prefix is
reused by later configures and build trees, and a build that finds an incomplete prefix rebuilds it
instead of using it. `DXC_ROOT` then resolves to the provisioned `release` prefix, and a successful
configure prints the runtime directory with the pinned version.

Unlike the Dawn archives, the DXC release is not compiler-specific: it ships runtime DLLs that Dawn
loads dynamically, so automatic provisioning is not limited to the MSVC toolchain.

## Optional manual DXC layout

To use a different DirectXShaderCompiler release, download a prebuilt archive from
[DirectXShaderCompiler Releases](https://github.com/microsoft/DirectXShaderCompiler/releases) and
extract it without changing its layout:

```text
C:\build_tools\dxc\
    bin\x64\dxcompiler.dll
    bin\x64\dxil.dll
    inc\
    lib\
```

Set `DXC_ROOT` to the extraction root, not to `bin` or `bin\x64`:

```powershell
setx DXC_ROOT "C:\build_tools\dxc"
```

CMake reads exactly `DXC_ROOT/bin/x64/dxcompiler.dll` and `DXC_ROOT/bin/x64/dxil.dll`, copies both
beside desktop WebGPU executables with `copy_if_different`, and includes them in the installed `bin`
directory. Do not copy them into the Dawn directory. `d3dcompiler_47.dll` remains in System32. An
explicit `DXC_ROOT` that lacks either DLL is an error; CMake does not silently replace it with the
pinned release.

## Verify

For automatic desktop provisioning, a successful configure prints the package directory beneath
`build/_deps/dawn`, `Dawn Debug library: ON`, the Release Tint path, and the DXC runtime path, for
example:

```text
DXC runtime: .../build/_deps/dxc/v1.10.2611/release/bin/x64 (pinned v1.10.2611)
```

A browser configure prints where its converter came from, for example
`WGSL converter: .../build/_deps/dawn/<version>/release/bin/tint.exe (pinned Dawn Release package)`
or `... (fetched from the pinned Dawn release)`.

For a manual single package, check:

```powershell
Test-Path "$env:DAWN_ROOT\lib\cmake\Dawn\DawnConfig.cmake"
Test-Path "$env:DAWN_ROOT\lib\webgpu_dawn.lib"
Test-Path "$env:DAWN_ROOT\bin\tint.exe"
```

For a manual DXC release, check:

```powershell
Test-Path "$env:DXC_ROOT\bin\x64\dxcompiler.dll"
Test-Path "$env:DXC_ROOT\bin\x64\dxil.dll"
```

There is no `webgpu_dawn.dll`. The two DXC DLLs are application-local runtime components and must
remain beside the installed executables; FXC remains a system component.
