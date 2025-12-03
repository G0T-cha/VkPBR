#version 450

layout (location = 0) out vec2 outUV;

void main()
{
    // 用 3 个顶点生成一个覆盖全屏的三角形
    // 使得 UV 坐标刚好覆盖 [0,1] 范围
    outUV = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(outUV * 2.0f - 1.0f, 0.0f, 1.0f);
}