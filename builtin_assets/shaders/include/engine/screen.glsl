#ifndef ENGINE_SCREEN_GLSL
#define ENGINE_SCREEN_GLSL

#include <engine/camera.glsl>

// Camera::UpdateProjectionMatrix builds a centered RH projection with device Z in [0,1].
// Pixel rows start at the top. The Vulkan projection already negates its Y scale.
vec3 reconstructWorld(vec2 pixel, vec2 extent, float depth) {
    mat4 proj = camera.cameras[pc.camera_id].proj;
    mat4 view = camera.cameras[pc.camera_id].view;
    vec2 ndc = pixel / extent * 2.0 - 1.0;
    float distanceZ = proj[3][2] / (depth + proj[2][2]);
    vec2 xy = ndc * vec2(1.0 / proj[0][0], -1.0 / abs(proj[1][1])) * distanceZ;
    return transpose(mat3(view)) * (vec3(xy, -distanceZ) - view[3].xyz);
}

#endif
