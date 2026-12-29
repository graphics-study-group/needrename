#version 450 core
#extension GL_ARB_shading_language_include : require
#extension GL_EXT_samplerless_texture_functions : require
#include <engine/deferred_inputs.glsl>
layout(location = 0) out vec4 color;
#include <engine/blinn_lighting.glsl>

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec4 geometry = texelFetch(gGeometry, p, 0);
    vec4 specular = vec4(texelFetch(gSurface, p, 0).rgb, decodeExponent(geometry.zw));
    color = lightBlinn(surfacePosition(p), decodeNormal(geometry.xy), texelFetch(gBase, p, 0).rgb,
                       texelFetch(gRadiance, p, 0).rgb, specular);
}
