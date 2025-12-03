#version 450

layout (location = 0) in vec3 inPos;

layout (push_constant) uniform PushConsts {
    mat4 view;
    mat4 proj;
} pushConsts;

layout (location = 0) out vec3 outUVW;

void main() 
{
    outUVW = inPos;
    // 欺骗位置：移除 View 矩阵的位移部分 (只保留旋转)
    // 这样天空盒会永远包围着相机，不会因为相机移动而靠近
    mat4 view = mat4(mat3(pushConsts.view));
    
    vec4 pos = pushConsts.proj * view * vec4(inPos, 1.0);
    
    // 欺骗深度：让 z = w，透视除法后 z/w = 1.0 (最大深度)
    // 确保天空盒永远渲染在最背景
    gl_Position = pos.xyww;
}