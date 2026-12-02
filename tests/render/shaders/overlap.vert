#version 460
// 深度テストの確認用（#30。テスト専用で、配布物には入れない）
//   重なった 2 つの三角形を描く（vkCmdDraw(6, 1, 0, 0)）。手前の緑を先に、奥の赤を後に描くので、
//   深度テストが効いていれば重なった部分は緑、効いていなければ赤になる。
//   reverse-Z（ADR-024）：深度は手前ほど大きい

layout(location = 0) out vec3 out_color;

// クリップ空間の位置（Vulkan は y が下向き）。z が深度
const vec3 kPositions[6] = vec3[](
    // 手前（z = 0.75）：中央の小さな三角形
    vec3(0.0, -0.3, 0.75), vec3(0.3, 0.3, 0.75), vec3(-0.3, 0.3, 0.75),
    // 奥（z = 0.25）：手前の三角形を覆う大きな三角形
    vec3(0.0, -0.9, 0.25), vec3(0.9, 0.9, 0.25), vec3(-0.9, 0.9, 0.25));

// 色（リニア）。最初の 3 頂点が緑、残りが赤
const vec3 kGreen = vec3(0.0, 1.0, 0.0);
const vec3 kRed = vec3(1.0, 0.0, 0.0);

void main()
{
    gl_Position = vec4(kPositions[gl_VertexIndex], 1.0);
    out_color = gl_VertexIndex < 3 ? kGreen : kRed;
}
