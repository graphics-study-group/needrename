#ifndef ENGINE_CAMERA_GLSL
#define ENGINE_CAMERA_GLSL

#define MAX_CAMERAS 16

struct CameraBufferStruct {
    mat4 view;
    mat4 proj;
};

layout(set = 1, binding = 0) uniform CameraBuffer{
    CameraBufferStruct cameras[MAX_CAMERAS];
} camera;

layout(push_constant) uniform ModelTransform {
    mat4 model;
    int camera_id;
    int model_mat_index;
} pc;

#endif
