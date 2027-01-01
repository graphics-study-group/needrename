#version 450 core
#extension GL_ARB_shading_language_include : require
#include <engine/gbuffer.glsl>
layout(location = 0) out vec4 base;
layout(location = 1) out vec4 surface;
layout(location = 2) out vec4 geometry;
layout(location = 3) out vec4 radiance;
#include <engine/pbr_surface.glsl>

void main() {
    PbrSurface s = samplePbr();
    base = vec4(s.albedo, s.metalness);
    // Split the octahedral shading normal across two UNORM8 pairs for narrow highlights.
    vec2 oct = round(encodeNormal(s.normal) * 65535.0);
    surface = vec4(floor(oct / 256.0) / 255.0, s.roughness, 0.0);
    geometry = vec4(encodeNormal(frag_normal), mod(oct, 256.0) / 255.0);
    radiance = vec4(s.emissive, 1.0);
}
