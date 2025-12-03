#version 450

layout (location = 0) in vec3 inUVW;
layout (location = 0) out vec4 outColor;

// 绑定 Cubemap
layout (binding = 0) uniform samplerCube samplerEnv;

void main() 
{
    // 采样环境图
    // vec3 color = texture(samplerEnv, inUVW).rgb;
    vec3 color = textureLod(samplerEnv, inUVW, 0.0).rgb;

    // --- 后处理 (保持与 shader.frag 一致) ---
    
    // Tone Mapping (Reinhard)
    color = color / (color + vec3(1.0));
    
    // Gamma Correction
    color = pow(color, vec3(1.0/2.2));

    outColor = vec4(color, 1.0);
}