#version 460
// メッシュ（#31。M2 の途中の仮の中身）。カメラの行列で位置を変換し、頂点の色を渡す
//   UBO は set 0・binding 0（rhi/vulkan/MeshRenderer.cpp の CameraUniforms と同じ並び）

#include "color.glsl"

layout(set = 0, binding = 0) uniform CameraUniforms
{
    // ワールド座標 → Vulkan のクリップ座標（reverse-Z・y の反転込み。ADR-025）
    mat4 viewProjection;
}
camera;

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_color; // sRGB

layout(location = 0) out vec3 out_color;

void main()
{
    gl_Position = camera.viewProjection * vec4(in_position, 1.0);
    out_color = srgbToLinear(in_color);
}
