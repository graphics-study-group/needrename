#ifndef ENGINE_DEFERRED_INPUTS_GLSL
#define ENGINE_DEFERRED_INPUTS_GLSL

#include <engine/screen.glsl>
#include <engine/gbuffer.glsl>

layout(set = 2, binding = 0) uniform texture2D gBase;
layout(set = 2, binding = 1) uniform texture2D gSurface;
layout(set = 2, binding = 2) uniform texture2D gGeometry;
layout(set = 2, binding = 3) uniform texture2D gRadiance;
layout(set = 2, binding = 4) uniform texture2D sceneDepth;

vec3 surfacePosition(ivec2 pixel) {
    return reconstructWorld(gl_FragCoord.xy, vec2(textureSize(sceneDepth, 0)), texelFetch(sceneDepth, pixel, 0).r);
}

#endif
