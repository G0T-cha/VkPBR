#version 450

// 从顶点着色器接收的数据
layout(location = 0) in vec3 inWorldPos;
layout(location = 1) in vec3 inColor;
layout(location = 2) in vec2 inTexCoord;
layout(location = 3) in mat3 inTBN;

struct PointLight {
    vec4 position;
    vec4 color;
};

// Uniform Buffer (为了获取相机和光源信息)
layout(binding = 0) uniform UniformBufferObject {
    //mat4 model;
    mat4 view;
    mat4 proj;
    vec3 camPos;
    float _pad;

    PointLight lights[4];

    float roughness;
    float metallic;
    float ao;

    int useAlbedoMap;
    int useNormalMap; 
    int useMetallicMap; 
    int useRoughnessMap; 
    int useAoMap;

    int useIBLLighting;
} ubo;

// --- PBR 材质贴图 (Binding 1~5) ---
// 目前 C++ 代码只绑定了 Binding 1，后续我们需要更新 C++ 来绑定剩下这些
layout(binding = 1) uniform sampler2D albedoMap;
layout(binding = 2) uniform sampler2D normalMap;
layout(binding = 3) uniform sampler2D metallicRoughnessMap;
layout(binding = 5) uniform sampler2D aoMap;
layout(binding = 6) uniform samplerCube irradianceMap;
layout(binding = 7) uniform samplerCube prefilterMap;
layout(binding = 8) uniform sampler2D brdfLUT;
layout(binding = 9) uniform samplerCube shadowMap;

layout(push_constant) uniform PushConsts {
    mat4 model;
    vec4 baseColorFactor;
    float metallicFactor;
    float roughnessFactor;
    float occlusionStrength;
    int useMetallicMap;
    int useRoughnessMap;
    int useNormalMap;
    int useOcclusionMap;
} pushConsts;

const float FAR_PLANE = 25.0;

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

// 粗糙度的菲涅尔
vec3 fresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness)
{
    return F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 calcPointLight(PointLight light, vec3 N, vec3 V, vec3 F0, vec3 albedo, float metallic, float roughness) {
    // 提取位置和颜色
    vec3 lightPos = light.position.xyz;
    vec3 lightColor = light.color.rgb;

    vec3 L = normalize(lightPos - inWorldPos);
    vec3 H = normalize(V + L);
    
    float distance = length(lightPos - inWorldPos);
    float attenuation = 1.0 / (distance * distance);
    vec3 radiance = lightColor * attenuation;

    // Cook-Torrance BRDF
    float NDF = DistributionGGX(N, H, roughness);
    float G   = GeometrySmith(N, V, L, roughness);      
    vec3 F    = fresnelSchlick(max(dot(H, V), 0.0), F0);

    vec3 numerator    = NDF * G * F;
    float denominator = 4.0 * max(dot(N, V), 0.0) * max(dot(N, L), 0.0) + 0.0001;
    vec3 specular = numerator / denominator;

    vec3 kS = F;
    vec3 kD = vec3(1.0) - kS;
    kD *= 1.0 - metallic;

    float NdotL = max(dot(N, L), 0.0);
    
    // 返回该光源贡献的 Radiance (Lo)
    return (kD * albedo / PI + specular) * radiance * NdotL;
}

float ShadowCalculation(vec3 fragPos, vec3 lightPos)
{
    // 1. 获取从光源指向片元的向量
    vec3 fragToLight = fragPos - lightPos;
    
    // 2. 获取当前片元的线性距离
    float currentDepth = length(fragToLight);
    
    // 3. 采样 Shadow Map (Cubemap)
    // 注意：我们在生成 Shadow Map 时存的是归一化距离 (dist / FAR_PLANE)
    // 所以采样出来的也是 [0, 1] 范围
    float closestDepth = texture(shadowMap, fragToLight).r;
    
    // 4. 将采样值还原为世界距离
    closestDepth *= FAR_PLANE;
    
    // 5. 加上一个 Bias 防止阴影粉刺
    float bias = 0.05; 
    float shadow = (currentDepth - bias) > closestDepth ? 1.0 : 0.0;
    
    // 6. 简单的 PCF (可选，为了演示先不做复杂采样)
    // 这里如果看起来边缘太硬，可以后续加 PCF
    
    return shadow;
}

void main() {
    // 1. Albedo (基础颜色)
    vec4 albedoSample = texture(albedoMap, inTexCoord);
    // 如果开关打开，用贴图；否则用白色(或其他默认色)
    vec3 albedo = (ubo.useAlbedoMap == 1) ? pow(albedoSample.rgb, vec3(2.2)) : vec3(1.0); 

    /*float metallic = ubo.metallic;
    if (ubo.useMetallicMap == 1) {
        metallic = mrSample.b; 
    }

    float roughness = ubo.roughness;
    if (ubo.useRoughnessMap == 1) {
        roughness = mrSample.g;
    }
    roughness = max(roughness, 0.05);*/

    vec4 mrSample = texture(metallicRoughnessMap, inTexCoord);

    // 2. 金属度计算
    // 逻辑：(开关 ? 采样值 : 1.0) * Factor
    float metalSample = (pushConsts.useMetallicMap == 1) ? mrSample.b : 1.0;
    float metallic = metalSample * pushConsts.metallicFactor;

    // 3. 粗糙度计算
    float roughSample = (pushConsts.useRoughnessMap == 1) ? mrSample.g : 1.0;
    float roughness = roughSample * pushConsts.roughnessFactor;
    roughness = max(roughness, 0.05);


    // 4. AO (环境光遮蔽)
    float aoSample = texture(aoMap, inTexCoord).r;
    float ao = (pushConsts.useOcclusionMap == 1) ? aoSample : ubo.ao;
    ao = 1.0 + pushConsts.occlusionStrength * (ao - 1.0);
    ao = clamp(ao, 0.0, 1.0);

    // 5. 法线处理
    vec3 N;
    if (pushConsts.useNormalMap == 1) {
        vec3 normalSample = texture(normalMap, inTexCoord).rgb;
        normalSample = normalSample * 2.0 - 1.0;   
        N = normalize(inTBN * normalSample);
    } else {
        N = normalize(inTBN[2]); // 使用几何法线 (TBN的第三列是N)
    }
    
    // 视线方向 V
    vec3 V = normalize(ubo.camPos - inWorldPos);

    // 基础反射率 F0
    // 非金属为 0.04，金属则使用反照率颜色
    vec3 F0 = vec3(0.04); 
    F0 = mix(F0, albedo, metallic);

    // --- 光照计算 (目前仅计算 1 个点光源) ---
    vec3 Lo = vec3(0.0);

    float shadow = ShadowCalculation(inWorldPos, ubo.lights[0].position.xyz);


    for(int i = 0; i < 4; ++i) {
        vec3 L = normalize(ubo.lights[i].position.xyz - inWorldPos);
        if (i == 0) {
            Lo += calcPointLight(ubo.lights[i], N, V, F0, albedo, metallic, roughness) * (1.0 - shadow);
        } else {
            // 其他光源暂时不产生阴影
            Lo += calcPointLight(ubo.lights[i], N, V, F0, albedo, metallic, roughness);
        }
        
        // Lo += calcPointLight(ubo.lights[i], N, V, F0, albedo, metallic, roughness);
    }

    vec3 ambient = vec3(0.0);

    if (ubo.useIBLLighting == 1) {
        // 基础向量
        vec3 R = reflect(-V, N); 
        float NdotV = max(dot(N, V), 0.0);

        R.y *= -1.0;

        // 2. 计算环境光菲涅尔 (kS)
        vec3 F = fresnelSchlickRoughness(NdotV, F0, roughness);
    
        // 3. 计算漫反射系数 (kD)
        vec3 kS = F;
        vec3 kD = 1.0 - kS;
        kD *= 1.0 - metallic;
    
        // 4. --- Diffuse IBL (漫反射部分) ---
        vec3 irradiance = texture(irradianceMap, N).rgb;
        vec3 diffuse    = irradiance * albedo;
    
        // 5. --- Specular IBL (镜面反射部分) --- 【新增核心逻辑】
        const float MAX_REFLECTION_LOD = 4.0; // 根据生成时的 Mip 层级设定 (512x512 = 9层，这里取大概值或精确值)
        // 5.1 根据粗糙度采样预过滤环境图 (粗糙度越高，采样的 Mip 级别越高/越糊)
        vec3 prefilteredColor = textureLod(prefilterMap, R, roughness * MAX_REFLECTION_LOD).rgb;
    
        // 5.2 采样 BRDF LUT (查找 Scale 和 Bias)
        vec2 brdf  = texture(brdfLUT, vec2(NdotV, roughness)).rg;
    
        // 5.3 组合镜面反射环境光
        vec3 specular = prefilteredColor * (F * brdf.x + brdf.y);

        // 6. 合并环境光 (应用 AO)
        ambient = (kD * diffuse + specular) * ao;
    }

    vec3 color = ambient + Lo;

    // --- HDR 色调映射 (Reinhard) ---
    color = color / (color + vec3(1.0));
    // --- Gamma 校正 ---
    color = pow(color, vec3(1.0/2.2)); 

    outColor = vec4(color, 1.0);
    //outColor = vec4(1.0, 1.0 ,0.0, 1.0);
}