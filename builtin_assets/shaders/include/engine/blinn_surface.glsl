#ifndef ENGINE_BLINN_SURFACE_GLSL
#define ENGINE_BLINN_SURFACE_GLSL

layout(location = 0) in vec3 frag_color;
layout(location = 1) in vec2 frag_uv;
layout(location = 2) in vec3 frag_normal;
layout(location = 3) in vec3 frag_position;

layout(set = 2, binding = 1) uniform sampler2D base_tex;
layout(set = 2, binding = 0) uniform Material {
    vec4 specular_color;
    vec4 ambient_color;
} material;

vec3 sampleBase() {
    return texture(base_tex, frag_uv).rgb * frag_color;
}

#endif
