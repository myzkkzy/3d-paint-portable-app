#version 460
// 三角形（#26 で追加、#27 で描画する）
//   頂点バッファは使わず、gl_VertexIndex から頂点を決める（vkCmdDraw(3, 1, 0, 0)）

#include "color.glsl"

layout(location = 0) out vec3 out_color;

// クリップ空間の位置（Vulkan は y が下向き）
const vec2 kPositions[3] = vec2[](vec2(0.0, -0.6), vec2(0.6, 0.6), vec2(-0.6, 0.6));

// 頂点の色（sRGB で指定し、リニアにして渡す）
const vec3 kColorsSrgb[3] =
    vec3[](vec3(0.937, 0.325, 0.314), vec3(0.400, 0.733, 0.416), vec3(0.259, 0.647, 0.961));

void main()
{
    gl_Position = vec4(kPositions[gl_VertexIndex], 0.0, 1.0);
    out_color = srgbToLinear(kColorsSrgb[gl_VertexIndex]);
}
