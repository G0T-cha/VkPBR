#version 450

// 输入属性 (对应 C++ Vertex 结构体)
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inColor;
layout(location = 2) in vec2 inTexCoord;
layout(location = 3) in vec3 inNormal;
layout(location = 4) in vec3 inTangent;

struct PointLight {
    vec4 position;
    vec4 color;
};

// Uniform Buffer (对应 C++ UniformBufferObject)
layout(binding = 0) uniform UniformBufferObject {
    //mat4 model;
    mat4 view;
    mat4 proj;
    vec3 camPos;
    //vec3 lightPos;
    //vec3 lightColor;
    float _pad;

    PointLight lights[4];

    float roughness;     // 即使不用，也要写上
    float metallic;
    float ao;

    int useAlbedoMap;
    int useNormalMap; 
    int useMetallicMap; 
    int useRoughnessMap; 
    int useAoMap;

} ubo;

layout(push_constant) uniform PushConsts {
    mat4 model;
    vec4 baseColorFactor;
    float metallicFactor;
    float roughnessFactor;
    float occlusionStrength; // 【新增】必须插在 int 之前，保持和 C++ 结构体顺序一致
    int useMetallicMap;
    int useRoughnessMap;
    int useNormalMap;
    int useOcclusionMap;
} pushConsts;

// 输出到片元着色器
layout(location = 0) out vec3 outWorldPos;
layout(location = 1) out vec3 outColor;
layout(location = 2) out vec2 outTexCoord;
layout(location = 3) out mat3 outTBN; // 切线空间矩阵

void main() {
    // 计算世界坐标
    vec4 worldPos = pushConsts.model * vec4(inPosition, 1.0);
    outWorldPos = worldPos.xyz;
    
    // 传递颜色和纹理坐标
    outColor = inColor;
    outTexCoord = inTexCoord;

    // --- 计算 TBN 矩阵 ---
    // 1. 将法线和切线变换到世界空间 (注意使用法线矩阵来处理非均匀缩放)
    //    这里简单起见使用 model 矩阵，如果只有旋转/平移是没问题的
    vec3 T = normalize(vec3(pushConsts.model * vec4(inTangent, 0.0)));
    vec3 N = normalize(vec3(pushConsts.model * vec4(inNormal, 0.0)));
    
    // 2. 使用 Gram-Schmidt 正交化重新正交化 T (修正 T 与 N 不垂直的情况)
    T = normalize(T - dot(T, N) * N);

    // 3. 计算副切线 (Bitangent)
    //    根据右手定则，B = cross(N, T)
    vec3 B = cross(N, T);

    // 4. 构建 TBN 矩阵
    outTBN = mat3(T, B, N);

    // 输出最终裁剪坐标
    gl_Position = ubo.proj * ubo.view * worldPos;
}