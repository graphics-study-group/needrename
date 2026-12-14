## MODIFIED Requirements

### Requirement: Framework internal directory layout

Framework SHALL organize its sources into PascalCase directories and keep host integration and component types in Framework.

#### Scenario: Framework source ownership

- **WHEN** the installed headers and source tree are inspected
- **THEN** `Framework/` root contains `MainClass.h`, `MainClass.cpp`, SystemManager
- **AND** `World/` contains Scene, WorldSystem, Handle, EventQueue
- **AND** `Object/` contains GameObject
- **AND** `Component/` contains component base + TransformComponent/RenderComponent/physics components and ScriptComponent
- **AND** `Scene/` contains SceneAsset, LevelAsset
- **AND** `Import/` contains GltfLoader, ObjLoader, Importer, ImportSharedUtil, ImportTypes, ScriptImporter, MaterialUtils, TextureImportUtils, UrdfLoader, UrdfTypes
- **AND** `Bridge/` contains PhysicsAdaptor, PhysicsDescriptors, Internal
- **AND** `Input/` contains Input
- **AND** `Script/` contains behavior bindings and render-graph script facade
- **AND** `Tools/` contains ShadowCascadeResources

#### Scenario: PascalCase directories exist

- **WHEN** the source tree is inspected
- **THEN** directories `World/`, `Object/`, `Component/`, `Import/`, `Bridge/`, `Input/`, and `Tools/` exist under `engine/Framework/`
- **AND** no lowercase `world/`, `object/`, or `component/` directories remain

#### Scenario: Import layer owned by Framework

- **WHEN** the source tree is inspected
- **THEN** `GltfLoader`, `ObjLoader`, `Importer`, `UrdfLoader`, and the import utilities exist under `engine/Framework/Import/`
- **AND** no loader or importer sources remain under `engine/Render/Loader/`

#### Scenario: Framework carries no C++ default frame builder

- **WHEN** the source tree is inspected
- **THEN** `engine/Framework/Tools/` contains no frame-pipeline builder
- **AND** the default frame pipeline exists only as the builtin script asset `builtin://pipeline/default_pipeline.asset`

### Requirement: Framework export contract

`Framework/framework_export.h` SHALL define `FRAMEWORK_API` keyed on `FRAMEWORK_DLL_EXPORTS` (dllexport when building the module, dllimport otherwise, empty on non-Windows). Every public class in the Framework module SHALL be annotated, including at minimum: `MainClass`, `SystemManager`, `WorldSystem`, `Scene`, `GameObject`, `Component`, all components, `SceneAsset`, `LevelAsset`, `Handle`, `EventQueue`, `Input`, `PhysicsAdaptor`, `GltfLoader`, `ObjLoader`, `Importer`, and the import utilities.

#### Scenario: Export macro exists and is applied

- **WHEN** the Framework headers are inspected
- **THEN** `framework_export.h` defines `FRAMEWORK_API`
- **AND** each public Framework class declaration carries `FRAMEWORK_API`

## REMOVED Requirements

### Requirement: Temporary render-graph builder is a Framework tool

**Reason**: `ComplexRenderGraphBuilder` no longer exists. The frame pipeline it built is now the builtin script asset `builtin://pipeline/default_pipeline.asset`, installed by `MainClass::InstallDefaultPipeline`, so the module has nothing to keep "as a placeholder to be moved into the scripting system".

**Migration**: Hosts that called `BuildDefaultRenderGraph` call `MainClass::InstallDefaultPipeline()` after loading the builtin assets, and read the installed graph through `MainClass::GetRenderGraph()` / `GetFinalColorAttachmentId()`. The shared shadow-resource helper it used (`ShadowCascadeResources`) stays in `Framework/Tools/` and is exposed to pipeline scripts through the facade's `AddShadowCascadePasses`.
