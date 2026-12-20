#version 330 core  // 指定 GLSL 3.30 核心模式。

// vec2、vec3、vec4 分别由 2、3、4 个浮点数组成。
in  vec2 TexCoord;   // in 接收当前片段的 (u, v)，由各顶点的纹理坐标插值得到。
out vec4 fragColor;  // out 输出当前片段的颜色 (红、绿、蓝、不透明度)。

// uniform 由 C++ 设置，同一次绘制中的所有片段共用。
// sampler2D 是二维纹理采样器，用来按坐标读取纹理。
uniform sampler2D tex_y;  // 纹理单元 0，亮度 Y。
uniform sampler2D tex_u;  // 纹理单元 1，色度 U。
uniform sampler2D tex_v;  // 纹理单元 2，色度 V。

// main 是片段着色器的入口。void 表示无返回值，结果写入 fragColor。
void main()
{
    // texture() 按纹理坐标采样，.r 读取红色通道中存放的 Y、U 或 V。
    vec3 yuv = vec3(texture(tex_y, TexCoord).r,
                    texture(tex_u, TexCoord).r,
                    texture(tex_v, TexCoord).r);

    // 按推流端的 BT.601 有限范围减去偏移量，除以 255 是为了匹配 0～1 的采样值。
    yuv -= vec3(16.0, 128.0, 128.0) / 255.0;

    // mat3 按列构造 3×3 矩阵，乘以 YUV 向量得到 RGB 颜色。
    vec3 rgb = mat3(1.164383,  1.164383, 1.164383,
                    0.0,      -0.391762, 2.017232,
                    1.596027, -0.812968, 0.0) * yuv;
    fragColor = vec4(rgb, 1.0);  // 第四个分量为 1.0，表示完全不透明。
}
