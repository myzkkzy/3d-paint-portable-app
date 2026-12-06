#version 460
// ストロークを始めるときの深度パス（#82、ADR-009、ADR-044）。カメラから見た深度だけを描く
//   画面に描くメッシュ（mesh.vert）と同じ行列で変換し、同じ深度になるようにする

layout(push_constant) uniform DepthConstants
{
    // ワールド座標 → Vulkan のクリップ座標（reverse-Z。ADR-025）
    mat4 viewProjection;
}
constants;

layout(location = 0) in vec3 in_position;

void main()
{
    gl_Position = constants.viewProjection * vec4(in_position, 1.0);
}
