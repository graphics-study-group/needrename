#version 450 core
#extension GL_ARB_shading_language_include : require
#include <engine/gbuffer.glsl>
layout(location = 0) out vec4 base;
layout(location = 1) out vec4 surface;
layout(location = 2) out vec4 geometry;
layout(location = 3) out vec4 radiance;
#include <engine/blinn_surface.glsl>

void main() {
    base = vec4(sampleBase(), 1.0);
    surface = vec4(material.specular_color.rgb, 0.0);
    geometry = vec4(encodeNormal(frag_normal), encodeExponent(material.specular_color.w));
    radiance = vec4(base.rgb * material.ambient_color.rgb, 1.0);
}
