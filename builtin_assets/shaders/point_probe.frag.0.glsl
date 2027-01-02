#version 450 core
#extension GL_ARB_shading_language_include : require
#extension GL_EXT_samplerless_texture_functions : require
#include <engine/shadow.glsl>

// Read back the shared lighting functions independently of BRDF and display mapping.
layout(set = 2, binding = 0) uniform texture2D previous;
layout(location = 0) out vec4 color;

void main() {
    const vec3 directions[10] = vec3[10](
        vec3(1,0,0), vec3(-1,0,0), vec3(0,1,0), vec3(0,-1,0), vec3(0,0,1), vec3(0,0,-1),
        vec3(1,1,0), vec3(1,1,1), vec3(1,0.999,0), vec3(0.999,1,0)
    );
    const float distances[7] = float[7](0.0, 1.0, 2.0, 5.0, 10.0, 11.0, 0.05);
    int x = int(gl_FragCoord.x);
    vec3 source = scene.noncasting_lights.light_source[3].xyz;
    vec3 axis = normalize(directions[x % 10]);
    vec4 params = scene.point_params[3];
    float visibility = pointVisibility(params, source + axis * 5.0, -axis, source);
    vec3 L, radiance;
    float strength = sampleAdditionalLight(0, source + vec3(distances[x % 7],0,0), -axis, L, radiance)
                     ? radiance.r : 0.0;
    float nearVisibility = pointVisibility(params, source + axis * 0.01, -axis, source);
    color = vec4(visibility, texelFetch(previous, ivec2(gl_FragCoord.xy), 0).r,
                 strength * (x % 7 == 6 ? 0.01 : 1.0), nearVisibility);
}
