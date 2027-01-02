# Proposal

## Why

Point lights currently illuminate at constant strength regardless of distance, and requesting shadows removes the light from the scene's lighting list. Local lighting needs a predictable radius and dynamic occlusion that agree across Forward, Deferred and both editor views, including meshes transformed by GPU physics.

## What Changes

- **BREAKING** Give point lights a serialized range of 10 world units by default and smooth inverse-square attenuation to zero at that range. Preserve authored color, intensity and shadow flags. Existing scenes may need intensity adjustments and previously ignored shadow requests will become visible.
- Keep the existing 16 additional lights. Grant dynamic shadows to the first four eligible point lights requesting them in creation order within that list. Additional admitted points still illuminate. Keep the single directional cascade slot independent.
- Refresh six faces per active point every frame. Use the same eligible renderer list for every face and the same model transforms as visible geometry. Defer spatial culling and shadow caching.
- Share point lighting and shadow evaluation across builtin PBR and Blinn-Phong in both pipelines. Allow custom material libraries to opt into point shadow casting.
- Expose point range, shadow requests and actual assignment in the editor. Keep directional cascade controls specific to directional lights.
- Add a shared scene shadow operation for graph authors. Preserve directional-only scripts and unshadowed point illumination where the graph supplies no point shadows.

## Capabilities

### New Capabilities

- `point-lighting` covers finite point illumination, shadow allocation, omnidirectional updates and matching results across pipelines.

### Modified Capabilities

- `directional-shadow-cascades` scopes the single caster, cascade controls and storage to directional lights and removes the prohibition on point shadows.
- `editor-shadow-light-role` distinguishes directional ownership from independent point requests, range and assignment.
- `renderer-shadow-cast-filter` defines how the renderer flag and material support govern participation in each shadow family.
- `default-render-pipeline` adds point shadow production and consumption to the builtin graphs with defined diagnostic behavior.
- `render-graph-scripting` adds a compatible scene shadow operation and updates the structural acceptance criteria for the shipped scripts.

## Impact

- Framework light collection and serialization, editor creation and inspection, scene data, shadow resources, graph bindings and both builtin Luau pipelines change together. No physics API changes or new dependencies are required.
- Vulkan and WebGPU need updated scene bindings and rebuilt builtin shaders. The fixed point depth array adds 24 MiB of texel storage. Four active lights can submit each eligible renderer 24 times for point shadows per frame.
- Verification covers old scenes and graphs, light allocation, projection and GPU transforms, shader layout, graph structure, diagnostic switches and image comparisons in both pipelines.
