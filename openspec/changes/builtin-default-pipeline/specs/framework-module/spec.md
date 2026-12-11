# framework-module

Delta spec for the Framework module layout. Change: `ComplexRenderGraphBuilder` is deleted, so the module no longer carries a temporary C++ render-graph builder; `Tools/` keeps the shared shadow-resource helper.

## MODIFIED Requirements

### Requirement: Framework internal directory layout

The Framework module SHALL organize its sources into PascalCase directories:

- `Framework/` root: `MainClass.h`, `MainClass.cpp`
- `World/`: Scene, WorldSystem, Handle, EventQueue (moved from `world/`)
- `Object/`: GameObject (moved from `object/`)
- `Component/`: component base + TransformComponent/RenderComponent/physics components (moved from `component/`)
- `Scene/`: SceneAsset, LevelAsset
- `Import/`: GltfLoader, ObjLoader, Importer, ImportSharedUtil, ImportTypes, MaterialUtils, TextureImportUtils, UrdfLoader, UrdfTypes
- `Bridge/`: PhysicsAdaptor, PhysicsDescriptors, Internal (moved from `world/physics/`)
- `Input/`: Input
- `Tools/`: ShadowCascadeResources

#### Scenario: PascalCase directories exist

- **WHEN** the source tree is inspected
- **THEN** directories `World/`, `Object/`, `Component/`, `Import/`, `Bridge/`, `Input/`, and `Tools/` exist under `engine/Framework/`
- **AND** no lowercase `world/`, `object/`, or `component/` directories remain

#### Scenario: Import layer owned by Framework

- **WHEN** the source tree is inspected
- **THEN** `GltfLoader`, `ObjLoader`, `Importer`, `UrdfLoader`, and the import utilities exist under `engine/Framework/Import/`
- **AND** no loader or importer sources remain under `engine/Render/Loader/`

#### Scenario: The Framework carries no render-graph builder of its own

- **WHEN** the source tree is inspected
- **THEN** `engine/Framework/Tools/` contains no frame-pipeline builder
- **AND** the default frame pipeline exists only as the builtin script asset `builtin://pipeline/default_pipeline.asset`

### Requirement: Framework export contract

`Framework/framework_export.h` SHALL define `FRAMEWORK_API` keyed on `FRAMEWORK_DLL_EXPORTS` (dllexport when building the module, dllimport otherwise, empty on non-Windows). Every public class in the Framework module SHALL be annotated, including at minimum: `MainClass`, `WorldSystem`, `Scene`, `GameObject`, `Component`, all components, `SceneAsset`, `LevelAsset`, `Handle`, `EventQueue`, `Input`, `PhysicsAdaptor`, `GltfLoader`, `ObjLoader`, `Importer`, and the import utilities.

#### Scenario: Export macro exists and is applied

- **WHEN** the Framework headers are inspected
- **THEN** `framework_export.h` defines `FRAMEWORK_API`
- **AND** each public Framework class declaration carries `FRAMEWORK_API`

## REMOVED Requirements

### Requirement: Temporary render-graph builder is a Framework tool

**Reason**: `ComplexRenderGraphBuilder` no longer exists. The frame pipeline it built is now the builtin script asset `builtin://pipeline/default_pipeline.asset`, installed by `MainClass::InstallDefaultPipeline`, so the module has nothing to keep "as a placeholder to be moved into the scripting system".

**Migration**: Hosts that called `BuildDefaultRenderGraph` call `MainClass::InstallDefaultPipeline()` after loading the builtin assets, and read the installed graph through `MainClass::GetRenderGraph()` / `GetFinalColorAttachmentId()`. The shared shadow-resource helper it used (`ShadowCascadeResources`) stays in `Framework/Tools/` and is exposed to pipeline scripts through the facade's `AddShadowCascadePasses`.
