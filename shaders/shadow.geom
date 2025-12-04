#version 450

layout (triangles) in;
// 输出 18 个顶点 (1个三角形 * 3个顶点 * 6个面)
layout (triangle_strip, max_vertices = 18) out;

// 这是一个新的 UBO，专门用于 Shadow Pass
// 我们需要传入 6 个 ViewProjection 矩阵
layout (binding = 0) uniform ShadowUniforms {
    mat4 shadowMatrices[6]; 
    vec4 lightPos; // .xyz = 光源位置, .w = far_plane (远平面距离)
} ubo;

layout(location = 0) in vec4 inWorldPos[]; // 从 Vertex Shader 接收的数组 (3个顶点)
layout(location = 0) out vec4 outFragPos;   // 输出给 Fragment Shader 的世界坐标

void main() 
{
    // 遍历 Cubemap 的 6 个面
    for(int face = 0; face < 6; ++face)
    {
        gl_Layer = face; // 【关键】指定当前输出到 Cubemap 的哪一层
        
        // 对三角形的每个顶点进行变换
        for(int i = 0; i < 3; ++i)
        {
            outFragPos = inWorldPos[i];
            // 将世界坐标变换到该面的裁剪空间
            gl_Position = ubo.shadowMatrices[face] * outFragPos;
            EmitVertex();
        }    
        EndPrimitive();
    }
}