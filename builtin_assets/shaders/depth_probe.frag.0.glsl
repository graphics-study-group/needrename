#version 450 core
#extension GL_ARB_shading_language_include : require
#extension GL_EXT_samplerless_texture_functions : require
#include <engine/screen.glsl>

layout(set = 2, binding = 0) uniform texture2D inputImage;
layout(set = 2, binding = 1, std430) readonly buffer ProbeTransforms {
    mat4 transforms[];
};
layout(location = 0) out vec4 color;

void main() {
    float z = texelFetch(inputImage, ivec2(gl_FragCoord.xy), 0).r;
    vec3 world = reconstructWorld(gl_FragCoord.xy, vec2(textureSize(inputImage, 0)), z);
    // Expose device depth, a buffer sentinel and transformed world XZ for RGBA8 readback.
    mat4 transform = transforms[0];
    color = vec4(z, transform[0][0], 0.5 + 0.25 * (transform * vec4(world, 1.0)).xz);
}
