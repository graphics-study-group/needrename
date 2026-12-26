# SDK consumer example

Build this standalone CMake project against an installed engine SDK.

| Target | Check |
| --- | --- |
| `sdk_consumer_minimal` | Link `needrename::Engine`, locate runtime data relative to the executable and report shader storage. |
| `sdk_consumer_script` | Link `needrename::EngineScript` and call a Luau module in a standalone VM. |
| `sdk_consumer_reflection` | Register a component derived from `Engine::Transform`, round-trip its archive and generate Luau declarations. |

## Defaults

The project uses `install/` and `.venv/` in the checkout by default. Override
them with `-DCMAKE_PREFIX_PATH=<prefix>` and `-DPython3_EXECUTABLE=<python>`.
Use an interpreter with `clang` and `mako` installed.

Install SDL3 and the Vulkan SDK (`VULKAN_SDK`). Match the consumer's Debug or
Release configuration to the installed SDK.

## Windows

Run these commands from the checkout root.

```powershell
cmake -S example\sdk_consumer -B example\sdk_consumer\build -G "Visual Studio 18 2026"
cmake --build example\sdk_consumer\build --config Release
```

Add the SDK DLLs to `PATH` and run the minimal example from the installed
`bin/` directory to exercise executable-relative data lookup.

```powershell
$env:PATH = "$PWD\install\bin;$env:PATH"
Remove-Item Env:\NEEDRENAME_DATA_ROOT -ErrorAction SilentlyContinue

Copy-Item .\example\sdk_consumer\build\Release\sdk_consumer_minimal.exe .\install\bin\
.\install\bin\sdk_consumer_minimal.exe
Remove-Item .\install\bin\sdk_consumer_minimal.exe

.\example\sdk_consumer\build\Release\sdk_consumer_reflection.exe
.\example\sdk_consumer\build\Release\sdk_consumer_script.exe
```

## Linux

```sh
source ~/VulkanSDK/current/setup-env.sh     # if the SDK is not already in the environment

cmake -S example/sdk_consumer -B example/sdk_consumer/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build example/sdk_consumer/build

prefix="$PWD/install"
export PATH="$prefix/bin:$PATH"
unset NEEDRENAME_DATA_ROOT
cp example/sdk_consumer/build/sdk_consumer_minimal "$prefix/bin/"
( cd /tmp && "$prefix/bin/sdk_consumer_minimal" )
rm "$prefix/bin/sdk_consumer_minimal"

example/sdk_consumer/build/sdk_consumer_reflection
example/sdk_consumer/build/sdk_consumer_script
```

Use `-DCMAKE_BUILD_TYPE=Debug` when the prefix was installed from a Debug build.

## Expected output

```text
data root          : <prefix>/share/needrename
resolved through   : executable-relative share/needrename
  builtin_assets : <prefix>/share/needrename/builtin_assets
  projects : <prefix>/share/needrename/projects
  assets : <prefix>/share/needrename/assets
  test_data : <prefix>/share/needrename/test_data
shader archives    : 12 (SPIR-V: 12, GLSL sources: 0)
shader storage form: baked SPIR-V

engine base type   : Engine::Transform registered
round trip         : speed=42.5 samples=3 z=3.0 -> PASSED
```

The `test_data` directory is optional. The script example reports success
through exit code 0.

## Script integration

For standalone tools, include `<Script/ScriptVM.h>`. Register host bindings
before the first `Load`. Each VM caches modules by name. Use `Instantiate` for
per-instance state, `Call` to invoke a function, and let the last reference release each instance.

For [Framework hosts](../../docs/system_management.md), pass application type
registration as the final argument to `MainClass::Initialize`. Framework manages
the VM and the lifecycle of `ScriptComponent` instances.

`needrename_add_reflection()` generates C++ registration and Luau declarations
together. Read the declaration path from the target for use with `luau-analyze`.

```cmake
get_target_property(declaration sdk_consumer_reflection NEEDRENAME_REFLECTION_DECLARATION)
```
