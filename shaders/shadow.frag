#version 450


layout(location = 0) in vec4 inFragPos;
layout(location = 1) in vec2 inTexCoord;

// 复用 Geometry Shader 的绑定，或者单独定义
layout (binding = 0) uniform ShadowUniforms {
    mat4 shadowMatrices[6];
    vec4 lightPos; // .xyz = 光源位置, .w = far_plane
} ubo;

layout(set = 1, binding = 1) uniform sampler2D albedoMap;

// 输出到 Color Attachment 0 (格式为 R32_SFLOAT)
layout(location = 0) out float outLightDistance;

void main()
{
    float alpha = texture(albedoMap, inTexCoord).a;
    if (alpha < 0.05) {
        discard;
    }

    // 1. 计算片元到光源的欧几里得距离
    float lightDistance = length(inFragPos.xyz - ubo.lightPos.xyz);
    
    // 2. 归一化到 [0, 1] 范围
    lightDistance = lightDistance / ubo.lightPos.w;
    
    // 3. 写入颜色缓冲
    outLightDistance = lightDistance;
    
    // 可选：也可以写入 gl_FragDepth，但在手动比较距离时，R32 分量更方便
    // gl_FragDepth = lightDistance; 
}