#version 460
// 三角形（#26 で追加、#27 で描画する）。頂点の色（リニア）を補間してそのまま出す

layout(location = 0) in vec3 in_color;

layout(location = 0) out vec4 out_color;

void main()
{
    out_color = vec4(in_color, 1.0);
}
