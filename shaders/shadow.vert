#version 450

layout(location = 0) in vec3 inPos;
layout(location = 2) in vec2 inTexCoord;

// 使用 PushConstant 传递模型矩阵，这与你现有的 PBR 渲染逻辑一致
layout(push_constant) uniform PushConsts {
    mat4 model;
} pushConsts;

layout(location = 0) out vec4 outWorldPos;

void main()
{
    // 只变换到世界空间，交给 Geometry Shader 处理后续
    outWorldPos = pushConsts.model * vec4(inPos, 1.0);
    gl_Position = outWorldPos;
}