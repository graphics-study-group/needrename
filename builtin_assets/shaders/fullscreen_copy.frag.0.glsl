#version 450
#extension GL_EXT_samplerless_texture_functions : require
layout(set = 2, binding = 0) uniform texture2D inputImage;
layout(location = 0) out vec4 color;

void main() {
    color = vec4(texelFetch(inputImage, ivec2(gl_FragCoord.xy), 0).rgb, 1.0);
}
