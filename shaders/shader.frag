#version 450

// 从顶点着色器接收的数据
layout(location = 0) in vec3 inWorldPos;
layout(location = 1) in vec3 inColor;
layout(location = 2) in vec2 inTexCoord;
layout(location = 3) in mat3 inTBN;

// Uniform Buffer (为了获取相机和光源信息)
layout(binding = 0) uniform UniformBufferObject {
    mat4 model;
    mat4 view;
    mat4 proj;
    vec3 camPos;
    vec3 lightPos;
    vec3 lightColor;
} ubo;

// --- PBR 材质贴图 (Binding 1~5) ---
// 目前 C++ 代码只绑定了 Binding 1，后续我们需要更新 C++ 来绑定剩下这些
layout(binding = 1) uniform sampler2D albedoMap;
layout(binding = 2) uniform sampler2D normalMap;
layout(binding = 3) uniform sampler2D metallicMap;
layout(binding = 4) uniform sampler2D roughnessMap;
layout(binding = 5) uniform sampler2D aoMap;

layout(location = 0) out vec4 outColor;

const float PI = 3.14159265359;

// --- PBR 核心函数 (Cook-Torrance BRDF) ---

// 1. 法线分布函数 (NDF) - Trowbridge-Reitz GGX
float DistributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;

    float num = a2;
    float denom = (NdotH2 * (a2 - 1.0) + 1.0);
    denom = PI * denom * denom;

    return num / denom;
}

// 2. 几何遮蔽函数 (Geometry) - Schlick-GGX
float GeometrySchlickGGX(float NdotV, float roughness) {
    float r = (roughness + 1.0);
    float k = (r * r) / 8.0;

    float num = NdotV;
    float denom = NdotV * (1.0 - k) + k;

    return num / denom;
}

float GeometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    float NdotV = max(dot(N, V), 0.0);
    float NdotL = max(dot(N, L), 0.0);
    float ggx2 = GeometrySchlickGGX(NdotV, roughness);
    float ggx1 = GeometrySchlickGGX(NdotL, roughness);

    return ggx1 * ggx2;
}

// 3. 菲涅尔方程 (Fresnel) - Schlick Approximation
vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

void main() {
    // 1. 采样纹理
    vec3 albedo = texture(albedoMap, inTexCoord).rgb;
    // 如果没有金属/粗糙度贴图，可以暂时用默认值代替 (比如 vec3(0.1) 和 vec3(0.5))
    // 为了防止崩溃，这里假设还没绑定 Texture 3,4,5，先用默认值测试
    // float metallic = texture(metallicMap, inTexCoord).r;
    // float roughness = texture(roughnessMap, inTexCoord).r;
    // float ao = texture(aoMap, inTexCoord).r;
    float metallic = 0.1;
    float roughness = 0.5;
    float ao = 1.0;

    // 2. 处理法线贴图
    // 从 [0, 1] 映射到 [-1, 1]
    //vec3 normalSample = texture(normalMap, inTexCoord).rgb;
    //normalSample = normalSample * 2.0 - 1.0;   
    // 使用 TBN 矩阵转换到世界空间
    // vec3 N = normalize(inTBN * normalSample);

    vec3 N = normalize(inTBN[2]);
    
    // 视线方向 V
    vec3 V = normalize(ubo.camPos - inWorldPos);

    // 基础反射率 F0
    // 非金属为 0.04，金属则使用反照率颜色
    vec3 F0 = vec3(0.04); 
    F0 = mix(F0, albedo, metallic);

    // --- 光照计算 (目前仅计算 1 个点光源) ---
    vec3 Lo = vec3(0.0);

    // 计算光照方向 L 和 半程向量 H
    vec3 L = normalize(ubo.lightPos - inWorldPos);
    vec3 H = normalize(V + L);
    
    // 光源衰减
    float distance = length(ubo.lightPos - inWorldPos);
    float attenuation = 1.0 / (distance * distance);
    vec3 radiance = ubo.lightColor * attenuation;

    // Cook-Torrance BRDF
    float NDF = DistributionGGX(N, H, roughness);   
    float G   = GeometrySmith(N, V, L, roughness);      
    vec3 F    = fresnelSchlick(max(dot(H, V), 0.0), F0);
       
    vec3 numerator    = NDF * G * F; 
    float denominator = 4.0 * max(dot(N, V), 0.0) * max(dot(N, L), 0.0) + 0.0001; // +0.0001 防止除零
    vec3 specular = numerator / denominator;
    
    // 能量守恒：漫反射 + 镜面反射 = 1.0
    vec3 kS = F;
    vec3 kD = vec3(1.0) - kS;
    kD *= 1.0 - metallic;	  

    // Lambert 漫反射
    float NdotL = max(dot(N, L), 0.0);        
    Lo += (kD * albedo / PI + specular) * radiance * NdotL;

    // --- 环境光 (Ambient) ---
    // 这里简单给个常数，真正的 PBR 需要 IBL (Image Based Lighting)
    vec3 ambient = vec3(0.03) * albedo * ao;
    
    vec3 color = ambient + Lo;

    // --- HDR 色调映射 (Reinhard) ---
    color = color / (color + vec3(1.0));
    // --- Gamma 校正 ---
    color = pow(color, vec3(1.0/2.2)); 

    outColor = vec4(color, 1.0);
    //outColor = vec4(1.0, 1.0 ,0.0, 1.0);
}