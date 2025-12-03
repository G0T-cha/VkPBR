#version 450

layout (location = 0) in vec3 inPos; 

layout(push_constant) uniform PushConsts {
    mat4 lightVP;
} pushConsts;

layout (location = 0) out vec3 outWorldPos;

void main() 
{  
    // 将模型位置转换为裁剪空间
    gl_Position = pushConsts.lightVP * vec4(inPos, 1.0);
}