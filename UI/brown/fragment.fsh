#version 330 core
in  vec2 TexCoord;
out vec4 fragColor;
uniform sampler2D tex_y;
uniform sampler2D tex_u;
uniform sampler2D tex_v;

void main()
{
    vec3 yuv = vec3(texture(tex_y, TexCoord).r,
                    texture(tex_u, TexCoord).r,
                    texture(tex_v, TexCoord).r);

    // 匹配推流端 BGRA 转 YUV420P 使用的 BT.601 有限范围。
    yuv -= vec3(16.0, 128.0, 128.0) / 255.0;
    vec3 rgb = mat3(1.164383,  1.164383, 1.164383,
                    0.0,      -0.391762, 2.017232,
                    1.596027, -0.812968, 0.0) * yuv;
    fragColor = vec4(rgb, 1.0);
}
