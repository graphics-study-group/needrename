#ifndef ENGINE_PBR_LIGHTING_GLSL
#define ENGINE_PBR_LIGHTING_GLSL

/*
 * Lambertian diffuse + Cook-Torrance microfacet specular BSDF.
 * Modified from https://github.com/Nadrin/PBR/blob/master/data/shaders/glsl/pbr_fs.glsl.
 */
#include <engine/camera.glsl>
#include <engine/shadow.glsl>
#define M_PI 3.1415926538
#define M_EPS (1e-5)

// GGX/Towbridge-Reitz normal distribution function.
// Uses Disney's reparametrization of alpha = roughness^2.
float ndfGGX(float cosLh, float roughness)
{
    float alpha   = roughness * roughness;
    float alphaSq = alpha * alpha;

    float denom = (cosLh * cosLh) * (alphaSq - 1.0) + 1.0;
    return alphaSq / (M_PI * denom * denom);
}

// Single term for separable Schlick-GGX below.
float gaSchlickG1(float cosTheta, float k)
{
    return cosTheta / (cosTheta * (1.0 - k) + k);
}

// Schlick-GGX approximation of geometric attenuation function using Smith's method.
float gaSchlickGGX(float cosLi, float cosLo, float roughness)
{
    float r = roughness + 1.0;
    float k = (r * r) / 8.0; // Epic suggests using this roughness remapping for analytic lights.
    return gaSchlickG1(cosLi, k) * gaSchlickG1(cosLo, k);
}

// Shlick's approximation of the Fresnel factor.
vec3 fresnelSchlick(vec3 F0, float cosTheta)
{
    return F0 + (vec3(1.0) - F0) * pow(1.0 - cosTheta, 5.0);
}

vec4 lightPbr(vec3 frag_position, vec3 frag_normal, vec3 shadingNormal, vec3 albedo,
              float metalness, float roughness, vec3 emissive) {
    // Remember that we are in view space, and the camera is at exactly (0,0,0).
    vec3 Lo = normalize((- camera.cameras[pc.camera_id].view * vec4(frag_position, 1.0)).xyz);
    vec3 N = normalize((camera.cameras[pc.camera_id].view * vec4(shadingNormal, 0.0)).xyz);
    float cosLo = max(0.0, dot(N, Lo));

    // Cascade selection works on the view space depth; the normal offset uses the
    // geometric normal, not the normal map's.
    const float view_depth = -(camera.cameras[pc.camera_id].view * vec4(frag_position, 1.0)).z;
    const vec3 geometric_normal = normalize(frag_normal);
    const float shadow_rotation = interleavedGradientNoise(gl_FragCoord.xy) * 2.0 * M_PI;

    // Specular reflection vector.
    vec3 Lr = 2.0 * cosLo * N - Lo;

    // Fresnel reflectance at normal incidence (for metals use albedo color).
    vec3 F0 = mix(vec3(0.04), albedo, metalness);

    vec3 directLighting = vec3(0);
    for(int i = 0; i < scene.noncasting_light_count; ++i)
    {
        vec3 Li = vec3(0.0f);
        if (scene.noncasting_lights.light_source[i].w == 0.0) // 0: directional light
            Li = normalize(mat3(camera.cameras[pc.camera_id].view) * -scene.noncasting_lights.light_source[i].xyz);
        else if (scene.noncasting_lights.light_source[i].w != 0.0) // 1: point light
            Li = normalize((camera.cameras[pc.camera_id].view * vec4(scene.noncasting_lights.light_source[i].xyz - frag_position, 0.0)).xyz);
        vec3 Lradiance = scene.noncasting_lights.light_color[i].rgb;
        vec3 Lh = normalize(Li + Lo);

        float cosLi = max(0.0, dot(N, Li));
        float cosLh = max(0.0, dot(N, Lh));

        vec3 F  = fresnelSchlick(F0, max(0.0, dot(Lh, Lo)));
        float D = ndfGGX(cosLh, roughness);
        float G = gaSchlickGGX(cosLi, cosLo, roughness);

        // Diffuse scattering happens due to light being refracted multiple times by a dielectric medium.
        // Metals on the other hand either reflect or absorb energy, so diffuse contribution is always zero.
        // To be energy conserving we must scale diffuse BRDF contribution based on Fresnel factor & metalness.
        vec3 kd = mix(vec3(1.0) - F, vec3(0.0), metalness);

        // Lambert diffuse BRDF.
        // We don't scale by 1/PI for lighting & material units to be more convenient.
        // See: https://seblagarde.wordpress.com/2012/01/08/pi-or-not-to-pi-in-game-lighting-equation/
        vec3 diffuseBRDF = kd * albedo;

        // Cook-Torrance specular microfacet BRDF.
        vec3 specularBRDF = (F * D * G) / max(M_EPS, 4.0 * cosLi * cosLo);

        // Total contribution for this light.
        directLighting += (diffuseBRDF + specularBRDF) * Lradiance * cosLi;
    }

    for(int i = 0; i < scene.casting_light_count; ++i)
    {
        // For directional lights, the light direction is fixed
        vec3 Li = normalize((mat3(camera.cameras[pc.camera_id].view) * -scene.casting_lights.light_source[i].xyz).xyz);
        vec3 Lradiance = scene.casting_lights.light_color[i].rgb;
        vec3 Lh = normalize(Li + Lo);

        float cosLi = max(0.0, dot(N, Li));
        float cosLh = max(0.0, dot(N, Lh));

        vec3 F  = fresnelSchlick(F0, max(0.0, dot(Lh, Lo)));
        float D = ndfGGX(cosLh, roughness);
        float G = gaSchlickGGX(cosLi, cosLo, roughness);

        // Diffuse scattering happens due to light being refracted multiple times by a dielectric medium.
        // Metals on the other hand either reflect or absorb energy, so diffuse contribution is always zero.
        // To be energy conserving we must scale diffuse BRDF contribution based on Fresnel factor & metalness.
        vec3 kd = mix(vec3(1.0) - F, vec3(0.0), metalness);

        // Lambert diffuse BRDF.
        vec3 diffuseBRDF = kd * albedo;

        // Cook-Torrance specular microfacet BRDF.
        vec3 specularBRDF = (F * D * G) / max(M_EPS, 4.0 * cosLi * cosLo);

        // Calculate the shadow factor with cascade selection and PCF
        float shadowCoef = calculateShadow(i, frag_position, geometric_normal, view_depth, shadow_rotation);

        // Total contribution for this light with shadow
        directLighting += shadowCoef * (diffuseBRDF + specularBRDF) * Lradiance * cosLi;
    }

    return vec4(directLighting + emissive, 1.0);
}

#endif
