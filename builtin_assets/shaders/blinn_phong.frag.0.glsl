#version 450 core
#extension GL_ARB_shading_language_include : require
#include <engine/interface.glsl>
layout(location = 0) out vec4 color;
#include <engine/blinn_surface.glsl>
#include <engine/blinn_lighting.glsl>

void main() {
    vec3 base = sampleBase();
    color = lightBlinn(frag_position, frag_normal, base, material.ambient_color.rgb * base, material.specular_color);
}
