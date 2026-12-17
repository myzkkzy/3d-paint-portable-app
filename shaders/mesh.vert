#version 460
// メッシュ（#31、#34、#81、#106）。カメラの行列で位置を変換し、法線・UV・ワールド座標の位置（視線の向きに使う）を
//   フラグメントシェーダーに渡す
//   UBO は set 0・binding 0（rhi/vulkan/MeshRenderer.cpp の FrameUniforms と同じ並び）

layout(set = 0, binding = 0) uniform FrameUniforms
{
    // ワールド座標 → Vulkan のクリップ座標（reverse-Z・y の反転込み。ADR-025）
    mat4 viewProjection;
    // xyz：表面から光源へ向かう向き（ワールド座標、長さ 1）。w は使わない
    vec4 directionToLight;
    // x：環境光の強さ、y：平行光源の強さ（ADR-028）
    vec4 lightIntensity;
    // ブラシカーソル（mesh.frag だけが使う）
    vec4 brushCursor;
}
frame;

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;

layout(location = 0) out vec3 out_normal;
layout(location = 1) out vec2 out_uv;
layout(location = 2) out vec3 out_position;

void main()
{
    // 頂点はワールド座標（ノードの変換は読み込み時に反映済み。ADR-026）なので、法線もそのまま使う
    gl_Position = frame.viewProjection * vec4(in_position, 1.0);
    out_normal = in_normal;
    out_uv = in_uv;
    out_position = in_position;
}
