## MODIFIED Requirements

### Requirement: Per-DLL reflection registration for Framework

The Framework module SHALL be parsed by its own reflection task `meta_framework` (scanning all `engine/Framework/` headers, including `MainClass.h` and `Input.h`), exposing `extern "C" FRAMEWORK_API void RegisterFrameworkTypes()`. `MainClass` SHALL invoke `RegisterFrameworkTypes()` after `RegisterRenderTypes()` in the registration chain.

#### Scenario: Registration chain order
- **WHEN** `MainClass::Initialize` runs the reflection registration chain
- **THEN** the invocation order SHALL be `RegisterCoreTypes()`, `RegisterRhiTypes()`, `RegisterAssetCoreTypes()`, `RegisterPhysicsTypes()`, `RegisterRenderTypes()`, `RegisterFrameworkTypes()`

#### Scenario: Metadata follows library ownership
- **WHEN** metadata and SDK declarations are generated from a clean tree
- **THEN** EngineScript requires no metadata target
- **AND** `meta_framework` provides ScriptAsset, ScriptComponent and ScriptPropertyBag exactly once

### Requirement: Framework internal directory layout

Framework SHALL organize its sources into PascalCase directories and keep host integration and component types in Framework.

#### Scenario: Framework source ownership

- **WHEN** the installed headers and source tree are inspected
- **THEN** `Framework/` root contains `MainClass.h`, `MainClass.cpp`, SystemManager
- **AND** `World/` contains Scene, WorldSystem, Handle, EventQueue
- **AND** `Object/` contains GameObject
- **AND** `Component/` contains component base + TransformComponent/RenderComponent/physics components
- **AND** `Scene/` contains SceneAsset, LevelAsset
- **AND** `Import/` contains GltfLoader, ObjLoader, Importer, ImportSharedUtil, ImportTypes, MaterialUtils, TextureImportUtils, UrdfLoader, UrdfTypes
- **AND** `Bridge/` contains PhysicsAdaptor, PhysicsDescriptors, Internal
- **AND** `Input/` contains Input
- **AND** `Script/` contains ScriptComponent, ScriptImporter, script assets, behavior bindings and the render-graph script facade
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
- **AND** the default frame pipeline exists only as the builtin script asset `builtin://pipeline/deferred_pipeline.asset`
