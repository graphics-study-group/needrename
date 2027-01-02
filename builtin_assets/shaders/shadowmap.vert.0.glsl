#version 450
#extension GL_ARB_shading_language_include : require
#include <engine/interface.glsl>

layout(location = 0) in vec3 vertex_position;

out gl_PerVertex 
{
    vec4 gl_Position;
};
 
void main()
{
    const int base = MAX_SHADOW_CASTING_LIGHTS * MAX_SHADOW_CASCADES;
    vec4 world = get_model_matrix() * vec4(vertex_position, 1.0);
    if (pc.camera_id < base)
        gl_Position = scene.casting_lights.light_vp_matrix[pc.camera_id] * world;
    else
        gl_Position = scene.point_vp[pc.camera_id - base] * world;
}
