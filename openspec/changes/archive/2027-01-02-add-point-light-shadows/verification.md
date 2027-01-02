# Point lighting verification

## Results

Windows MSVC Debug with Vulkan passed the eight selected CTest cases. Desktop WebGPU Release passed the four applicable cases.

| Coverage | Vulkan | WebGPU |
| --- | --- | --- |
| Shader constants, script pipeline, physics offscreen and deferred physics offscreen | 4 passed | 4 passed |
| Explicit Forward graph structure, model buffer ownership and initialization, Luau pipeline analysis | 4 passed | Covered in part by the shared script test |
| Additional reversed pipeline order | Passed | Passed |
| Windowed directional shadow regression | 300 frames, exit 0 | Vulkan test |

The staged SPIR-V and WGSL interfaces for the two Forward models, two Deferred lighting templates and shadow vertex program all report a 2672-byte scene block and the point texture and comparison sampler at 4 and 5 in the split layout. All 20 staged builtin SPIR-V modules passed standalone validation for Vulkan 1.3.

## Image and graph checks

- At 1280 × 720 the ordinary point fixture had 395,490 measured surface pixels. Zero exceeded 6/255 per RGB channel on either backend. The test also checks absolute changes from increasing range, blocking a point, removing occlusion through both diagnostic modes and moving a fifth request into slot 3. A second green light retains its contribution when the red point is occluded.
- The fullscreen probe exercises the actual shared GLSL functions. For a unit source with range 10, the expected rounded 8-bit coefficients at 0, 1, 2, 5, 10 and 11 units are 0, 255, 64, 9, 0 and 0. The test allows one quantization step and checks the near-source cap separately.
- An offscreen rig checks the six axes, equal components, both sides of a face boundary, a corner, near-plane visibility and the last slot. Two passes in one graph read different shadow families. Moving all blockers away clears old depths. Reintroducing one blocker changes only its direction. The test also exercises legacy scripts, missing material tags, an opted-out caster, model storage growth, graph replacement, resize and level replacement.
- The physics test compares shadowed and unshadowed floor pixels before and after ten simulation steps with an offset sphere mesh. The offset child and its shadow move with the GPU body.
- To reproduce the captures, run `script_pipeline_test --capture <existing-output-directory>`. The point images are `point-forward.rgba` and `point-deferred.rgba`, tightly packed RGBA8. Use `--deferred-first` separately to reverse pipeline order.

## Editor recording

A bounded 13-frame Vulkan editor run used temporary instrumentation at the renderer list and indexed draw calls. Both Scene and Game drew each frame. The editor entered play on frame 5, requested a 971 × 621 window on frame 6 and stopped on frame 9. The three eligible renderers had one draw each. Counts below are per frame and exclude directional cascades.

| Frames | Assigned points | Point faces | Point draws | Lit views |
| --- | ---: | ---: | ---: | ---: |
| 1–2 | 0 | 0 | 0 | 2 |
| 3–6 | 1 | 6 | 18 | 2 |
| 7–10 | 4 | 24 | 72 | 2 |
| 11–13 | 0 | 0 | 0 | 2 |

Play used model matrix indices 0 and 1 on the two physics-driven renderers. Stopping returned them to the CPU transform path. The diagnostic hooks were removed and the editor rebuilt. The menu preset and inspector conditions were checked in source and compiled. Assignment and stored values were tested through the scene API. The run did not automate inspector clicks.

## Known limitations

- When the point lies exactly on the test cube's edge, 7,245 green-channel pixels exceed tolerance with either shadow setting. That case remains a diagnostic. The ordinary placement threshold is unchanged.
- Vulkan validation reported invalid nonsemantic debug line information in the unchanged physics modules `accumulate_fixed_position.comp.spv` and `accumulate_hinge_position.comp.spv`. Standalone `spirv-val --relax-block-layout --target-env vulkan1.3` reproduced both diagnostics. No point shadow attachment or synchronization errors were observed.
- The point range check applies at runtime. AnnoRefl's handling of non-finite values on disk is unchanged. GPU-only transforms of light sources, spatial culling and shadow caching remain outside this change.
