#ifndef ENGINE_PBR_SURFACE_GLSL
#define ENGINE_PBR_SURFACE_GLSL

layout(location = 0) in vec3 frag_color;
layout(location = 1) in vec2 frag_uv;
layout(location = 2) in vec3 frag_normal;
layout(location = 3) in vec3 frag_position;
layout(location = 4) in vec4 frag_tangent;

layout(std140, set = 2, binding = 0) uniform Material {
    float metalnessFactor;
    float roughnessFactor;
    vec4 emissiveFactor;
    vec4 albedoFactor;
} material;
// One binding per texture, with the next slot left free for its sampler: a runtime whose
// shader language has no combined image sampler declares the sampler there (see
// `Rhi::SplitSamplerBinding`), so two adjacent textures would otherwise claim the same slot.
layout (set=2, binding=1) uniform sampler2D albedoSampler;
layout (set=2, binding=3) uniform sampler2D MRAOSampler;
layout (set=2, binding=5) uniform sampler2D normalSampler;
layout (set=2, binding=7) uniform sampler2D emissiveSampler;

vec3 sampleWorldNormal()
{
    vec3 geometric_normal = normalize(frag_normal);
    vec3 tangent = normalize(frag_tangent.xyz);
    vec3 bitangent = normalize(cross(geometric_normal, tangent)) * frag_tangent.w;
    vec3 tangent_normal = texture(normalSampler, frag_uv).xyz * 2.0 - 1.0;

    mat3 TBN = mat3(tangent, bitangent, geometric_normal);
    return normalize(TBN * tangent_normal);
}

struct PbrSurface {
    vec3 albedo;
    float metalness;
    float roughness;
    vec3 emissive;
    vec3 normal;
};
PbrSurface samplePbr() {
    vec3 albedo = texture(albedoSampler, frag_uv).rgb * material.albedoFactor.rgb;

    const float metalness = texture(MRAOSampler, frag_uv).r * material.metalnessFactor;
    const float roughness = texture(MRAOSampler, frag_uv).g * material.roughnessFactor;

    vec3 emissive = texture(emissiveSampler, frag_uv).rgb * material.emissiveFactor.rgb;

    return PbrSurface(albedo, metalness, roughness, emissive, sampleWorldNormal());
}

#endif
