/*
 * Lambertian diffuse + Cook-Torrance microfacet specular BSDF.
 * Modified from https://github.com/Nadrin/PBR/blob/master/data/shaders/glsl/pbr_fs.glsl.
 */
#version 450 core
#extension GL_ARB_shading_language_include : require
#include <engine/interface.glsl>
layout(location = 0) out vec4 color;
#include <engine/pbr_surface.glsl>
#include <engine/pbr_lighting.glsl>

void main() {
    PbrSurface s = samplePbr();
    color = lightPbr(frag_position, frag_normal, s.normal, s.albedo, s.metalness, s.roughness, s.emissive);
}
