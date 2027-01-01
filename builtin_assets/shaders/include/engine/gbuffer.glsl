#ifndef ENGINE_GBUFFER_GLSL
#define ENGINE_GBUFFER_GLSL

// World normals use octahedral encoding in two unsigned channels.
vec2 foldOct(vec2 p) {
    return (1.0 - abs(p.yx)) * mix(vec2(-1.0), vec2(1.0), greaterThanEqual(p, vec2(0.0)));
}
vec2 encodeNormal(vec3 n) {
    n /= dot(abs(n), vec3(1.0));
    return (n.z < 0.0 ? foldOct(n.xy) : n.xy) * 0.5 + 0.5;
}
vec3 decodeNormal(vec2 v) {
    vec2 p = v * 2.0 - 1.0;
    vec3 n = vec3(p, 1.0 - abs(p.x) - abs(p.y));
    if (n.z < 0.0) n.xy = foldOct(n.xy);
    return normalize(n);
}
// Preserve fractional exponents without clamping them to [0,1].
vec2 encodeExponent(float exponent) {
    uint bits = packHalf2x16(vec2(exponent, 0.0));
    return vec2(bits & 255u, bits >> 8u) / 255.0;
}
float decodeExponent(vec2 v) {
    uvec2 bytes = uvec2(round(v * 255.0));
    return unpackHalf2x16(bytes.x | (bytes.y << 8u)).x;
}

#endif
