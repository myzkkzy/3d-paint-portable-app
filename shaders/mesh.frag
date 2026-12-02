#version 460
// メッシュ（#31。M2 の途中の仮の中身）。頂点の色（リニア）をそのまま出す

layout(location = 0) in vec3 in_color;

layout(location = 0) out vec4 out_color;

void main()
{
    out_color = vec4(in_color, 1.0);
}
