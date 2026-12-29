#version 450 core
#extension GL_ARB_shading_language_include : require
#extension GL_EXT_samplerless_texture_functions : require
#include <engine/deferred_inputs.glsl>
layout(location = 0) out vec4 color;
#include <engine/pbr_lighting.glsl>

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec4 base = texelFetch(gBase, p, 0);
    vec4 surface = texelFetch(gSurface, p, 0);
    vec4 geometry = texelFetch(gGeometry, p, 0);
    vec3 normal = decodeNormal(geometry.xy);
    color = lightPbr(surfacePosition(p), normal, decodeNormal((surface.xy * 256.0 + geometry.zw) / 257.0), base.rgb, base.a,
                     surface.z, texelFetch(gRadiance, p, 0).rgb);
}
