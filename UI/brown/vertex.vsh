#version 330 core  // 指定 GLSL 3.30 核心模式。

// layout(location = ...) 指定顶点属性编号，in 接收 C++ 顶点数组中对应的数据。
layout (location = 0) in vec3 aPos;       // 每个顶点的前 3 个浮点数，表示位置 (x, y, z)。
layout (location = 1) in vec2 aTexCoord;  // 每个顶点的后 2 个浮点数，表示纹理坐标 (u, v)。
out vec2 TexCoord;  // out 输出纹理坐标，OpenGL 插值后传给片段着色器。

// 绘制时，GPU 调用 main 处理当前顶点。void 表示无返回值。
void main()
{
    // gl_Position 是内置的位置输出。vec4 的第四个分量 w 设为 1，除以 w 后坐标不变。
    // 将 y 取反，让视频首行 (v = 0) 显示在画面顶部。
    gl_Position =  vec4(aPos.x, -aPos.y, aPos.z, 1.0);
    TexCoord = aTexCoord;
}
