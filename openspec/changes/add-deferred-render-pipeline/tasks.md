# Tasks

## 1. Shader interfaces and surface evaluation

- [x] 1.1 Confirm stage 1 read-only depth and stencil and stage 2 fullscreen binding fixtures work on both backends. Capture forward baselines for both models with the same camera, lighting and output settings.
- [x] 1.2 Split guarded scene, camera, object and screen includes. Keep `interface.glsl` compatible and verify reflected layouts, constant offsets and model matrices at set 0 binding 3 against the live scene layout.
- [x] 1.3 Extract per-model surface sampling and lighting functions. Compare the refactored forward shaders to the captured baselines including normal maps, emissive, non-integer shininess and cascade bias.
- [x] 1.4 Specify and test the G-Buffer codec, attachment limits, channel ranges and quantified error tolerances. Record round-trip results for both normals, material factors, highlights and HDR contributions in the Wiki.
- [x] 1.5 Implement raw depth reconstruction with the selected camera. Test projected reference points at asymmetric pixel positions and a nonzero camera slot on Vulkan and WebGPU.

## 2. Material assets and stencil routing

- [x] 2.1 Add `GBuffer` templates to both builtin libraries. Verify `Lit` and `Shadowmap` lookup, existing instance parameters and mesh layouts still work, and each writer fills all expected output locations.
- [x] 2.2 Configure masked replacement on a successful depth and stencil test. Read back a diagnostic image for both overlap orders, both nearer models, background and preserved upper bits.
- [x] 2.3 Add separate PBR and Blinn-Phong fullscreen lighting templates with read-only equal tests. Verify matching references, disjoint pixel coverage and draw-order independence in one pass.
- [x] 2.4 Document the model table, masks, writer and reader contract. Prove the extension path with a project-only third model using reference 3 and one additional scripted draw, with no engine or builtin lighting shader edits.

## 3. Scripted frame and distribution

- [x] 3.1 Register the deferred ScriptAsset and sidecar. Extend the pipeline analyzer inputs and verify both builtin scripts load from their mounted paths with deferred as the default.
- [x] 3.2 Declare model and shadow imports, G-Buffer, lighting, skybox and output composition. Assert compiled dependencies, one lighting scope, two explicit model draws and a valid final writer.
- [x] 3.3 Honor background, camera absence, shadow skips, compute skip and GUI opt-in. Verify clear-only areas, skybox coverage, a defined no-compute output and GUI load/store behavior.
- [x] 3.4 Verify staged assets, GUID references, shader reflection, SPIR-V and WGSL baking plus the supported GLSL developer path. Confirm the packaged pipeline runs without source-only dependencies.
- [x] 3.5 Update the Wiki and pipeline guide with actual asset paths, verified interfaces and limitations. Check the project extension example against the installed assets.

## 4. Cross-pipeline acceptance

- [x] 4.1 Run the same mixed scene through separate forward and deferred starts on both backends. Record per-model differences against the chosen tolerances, including shadowed surfaces and moving GPU physics objects.
- [x] 4.2 Capture validation and output evidence across odd extents, resize, minimized-window recovery, headless rendering and GUI presentation. Verify no stale views, missing pixels or validation errors.
- [x] 4.3 Select the forward script explicitly without editing the level or materials. Verify the original graph structure and existing forward regression suite still pass.
