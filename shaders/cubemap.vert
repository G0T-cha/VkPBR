#version 450

layout(location = 0) in vec3 inPos;

layout(push_constant) uniform PushConsts {
    mat4 view;
    mat4 proj;
} pushConsts;

layout(location = 0) out vec3 localPos;

void main() {
    localPos = inPos;
    gl_Position = pushConsts.proj * pushConsts.view * vec4(inPos, 1.0);
}