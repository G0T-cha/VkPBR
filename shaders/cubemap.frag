#version 450

layout(location = 0) in vec3 localPos;
layout(location = 0) out vec4 outColor;

layout(binding = 0) uniform sampler2D equirectangularMap;

const vec2 invAtan = vec2(0.1591, 0.3183);

vec2 SampleSphericalMap(vec3 v) {
    vec2 uv = vec2(atan(v.z, v.x), asin(v.y));
    uv *= invAtan;
    uv += 0.5;
    return uv;
}

void main() {
    // 归一化方向向量
    vec2 uv = SampleSphericalMap(normalize(localPos));
    
    // 采样 HDR 颜色
    // vec3 color = texture(equirectangularMap, uv).rgb;
    vec3 color = textureLod(equirectangularMap, uv, 0.0).rgb;
    
    outColor = vec4(color, 1.0);
}