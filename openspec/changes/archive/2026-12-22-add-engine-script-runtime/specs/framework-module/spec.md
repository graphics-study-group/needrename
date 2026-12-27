## MODIFIED Requirements

### Requirement: Framework builds as EngineFramework shared library

Framework SHALL build from `engine/Framework/` as EngineFramework with private `FRAMEWORK_DLL_EXPORTS` and a private link to EngineScript. Native builds SHALL produce EngineFramework.dll on Windows. Browser builds SHALL retain static linkage. `EngineLibFramework` SHALL remain absent.

#### Scenario: EngineFramework target exists
- **WHEN** the CMake configuration is generated for a native build
- **THEN** a target named `EngineFramework` exists and is a SHARED library
- **AND** no target named `EngineLibFramework` exists

#### Scenario: Build produces EngineFramework.dll
- **WHEN** `cmake --build --preset msvc-debug` completes
- **THEN** `EngineFramework.dll` exists in the build output directory
- **AND** the DLL is available alongside the other engine modules

#### Scenario: Framework links Rhi symbols directly
- **WHEN** `EngineFramework` is linked
- **THEN** symbols used by `PhysicsAdaptor.cpp` (e.g. `Rhi::DeviceContext`, `Rhi::SubmissionHelper`) resolve through the explicit PRIVATE `EngineRhi` link

#### Scenario: Framework dependency direction
- **WHEN** the Framework target is inspected
- **THEN** its public dependencies include `EngineLibHeaderInterface`, `AnnoRefl` and `EngineDepGlm`
- **AND** its private dependencies include `EngineScript`, `EngineRender`, `EnginePhysics`, `EngineAssetCore`, `EngineRhi`, `EngineCore`, `EngineDepRhiBackend`, `EngineDepSdl`, `EngineDepJson`, `EngineDepImgui`, `tinyxml2`, `fastgltf`, `tinyobjloader`, `stb`, `ktx` and `meta_framework`
- **AND** EngineScript has no reverse dependency on EngineFramework

### Requirement: Per-DLL reflection registration for Framework

The Framework module SHALL be parsed by its own reflection task `meta_framework` (scanning all `engine/Framework/` headers, including `MainClass.h` and `Input.h`), exposing `extern "C" FRAMEWORK_API void RegisterFrameworkTypes()`. `MainClass` SHALL invoke `RegisterFrameworkTypes()` after `RegisterScriptTypes()` in the registration chain.

#### Scenario: Registration chain order
- **WHEN** `MainClass::Initialize` runs the reflection registration chain
- **THEN** the invocation order SHALL be `RegisterCoreTypes()`, `RegisterRhiTypes()`, `RegisterAssetCoreTypes()`, `RegisterPhysicsTypes()`, `RegisterRenderTypes()`, `RegisterScriptTypes()`, `RegisterFrameworkTypes()`

#### Scenario: Metadata follows library ownership
- **WHEN** metadata and SDK declarations are generated from a clean tree
- **THEN** `meta_script` provides ScriptAsset without depending on `meta_framework`
- **AND** `meta_framework` consumes script metadata and provides ScriptComponent and ScriptPropertyBag exactly once
