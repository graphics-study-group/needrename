# Spec Delta

## Purpose

Provide an optional opaque deferred frame that uses existing scene materials and lets projects extend shading through templates, shaders and pipeline scripts.

## ADDED Requirements

### Requirement: The host can choose either builtin pipeline

The engine SHALL ship `builtin://pipeline/deferred_pipeline.asset` with a Luau sidecar. The forward script SHALL remain the default. The same level, camera, lights, material instances and render-owned model matrices SHALL work with either choice without a scene conversion.

#### Scenario: The same scene starts twice

- **WHEN** a host starts once with the default and once with the deferred script
- **THEN** the default uses its existing forward lit pass and the deferred frame uses a G-Buffer and fullscreen lighting
- **AND** loading the scene requires no edits to its material references

### Requirement: Geometry records the nearest visible surface

The deferred script SHALL draw opaque renderers with the `GBuffer` tag. PBR and Blinn-Phong libraries SHALL retain `Lit` and `Shadowmap` and supply compatible G-Buffer templates. Passing geometry SHALL store the material inputs, depth and shading model of the same visible surface. Hidden fragments SHALL leave the visible model unchanged.

#### Scenario: Two models overlap

- **WHEN** PBR and Blinn-Phong objects overlap at distinct depths and the submission order is reversed
- **THEN** the nearer object's surface and model win in both orders
- **AND** the result also holds with the other model placed nearer

#### Scenario: Existing parameters survive the split

- **WHEN** a PBR instance uses albedo factors, roughness, metalness, normal and emissive maps and a Blinn-Phong instance uses vertex color, ambient, specular and shininess
- **THEN** varying each input has the corresponding forward shading effect within the documented encoding tolerances

### Requirement: Stencil routes model-specific fullscreen draws

The builtin deferred pipeline SHALL reserve the low four stencil bits for model selection. Zero denotes background, one PBR, two Blinn-Phong and three through fifteen project models. One graphics lighting pass SHALL explicitly draw a separate fullscreen template for each configured model. Draws SHALL test masked equality, preserve depth and stencil and replace color only at matching pixels.

#### Scenario: Two draws share one HDR result

- **WHEN** the lighting pass records the PBR and Blinn-Phong draws in either order
- **THEN** each visible surface is shaded once by its own model, background retains its initial color and neither draw overwrites the other's result

#### Scenario: Other stencil bits are in use

- **WHEN** the upper four bits already contain a pattern before geometry writes its classification
- **THEN** classification preserves the pattern and lighting ignores it

#### Scenario: A project supplies a third shading model

- **WHEN** a project adds a compatible G-Buffer writer with reference three, a matching lighting template and shader, and one explicit draw in its pipeline script
- **THEN** its surfaces render alongside the builtin models without changing engine code or editing either builtin lighting shader

### Requirement: Lighting uses the selected view and existing shadow behavior

Lighting SHALL sample the stored depth at the corresponding pixel and reconstruct positions for the selected camera. Both pipelines SHALL retain compatible scene and camera bindings, geometric-normal shadow bias, cascade selection and per-model lighting behavior. Existing shaders including `interface.glsl` SHALL continue to compile with their existing bindings.

#### Scenario: View changes reveal reconstruction errors

- **WHEN** a nonzero camera slot looks at asymmetric geometry with a normal-mapped receiver and a moving shadow caster
- **THEN** surface orientation, lighting and shadow placement agree with forward reference captures within recorded tolerances on each supported backend

#### Scenario: A physics-driven object moves

- **WHEN** GPU physics changes an object's render-owned model matrix
- **THEN** its visible geometry and shadow move together using the same transform source

### Requirement: The deferred frame delivers a defined output

The deferred frame SHALL honor the host background, skybox, diagnostic skip flags and explicit GUI choice. It SHALL provide a defined presentable color at the current drawable extent, preserve opaque coverage and support the existing post-processing path.

#### Scenario: Background and overlay are composed

- **WHEN** the scene contains uncovered pixels and a skybox, and the host enables GUI
- **THEN** the skybox fills only the background and the overlay loads and composites over the completed image
- **AND** a host without GUI records no overlay pass

#### Scenario: A frame has no active camera

- **WHEN** a frame has no active camera
- **THEN** it has a defined host background without stale geometry or an invalid camera lookup

#### Scenario: Diagnostics and resize remain usable

- **WHEN** shadow passes, shadow draws or compute passes are disabled in separate runs and the target is resized to an odd extent
- **THEN** the requested work is omitted, no unavailable resource is consumed and the full output remains defined
