#version 460
// 投影スタンプ（#82、ADR-009、ADR-044）。メッシュを UV 空間に広げて描き、
//   テクスチャの各テクセルに対応する表面の点（ワールド座標）と法線を、フラグメントシェーダーに渡す。
//   UV の (0, 0) がテクスチャの左上（合成・表示と同じ。ADR-043）

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;

layout(location = 0) out vec3 out_position;
layout(location = 1) out vec3 out_normal;

void main()
{
    out_position = in_position;
    out_normal = in_normal;
    gl_Position = vec4((in_uv * 2.0) - 1.0, 0.0, 1.0);
}
