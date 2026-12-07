#version 460
#extension GL_GOOGLE_include_directive : require
// 一番近い UV アイランドのテクセルを広げる（#85、ADR-047。jump flooding の 1 回分）
//   stride だけ離れた 8 方向と自分が知っている「一番近いテクセル」のうち、自分から一番近いものを残す。
//   stride を半分にしながら 1 まで繰り返す。頂点シェーダーは composite.vert（全体を覆う三角形）

#include "seam.glsl"

// 前の回の結果
layout(set = 0, binding = 0) uniform sampler2D previous_offsets;

// render/SeamPadding.cpp の StepConstants
layout(push_constant) uniform StepConstants
{
    // x：調べる間隔（テクセル）、y：広げる距離の上限（テクセル）
    ivec4 values;
}
constants;

layout(location = 0) in vec2 in_uv;

layout(location = 0) out vec4 out_offset;

void main()
{
    const ivec2 size = textureSize(previous_offsets, 0);
    const ivec2 texel = ivec2(in_uv * vec2(size));
    const int stride = constants.values.x;
    const int limit = constants.values.y;
    int best_distance = (limit * limit) + 1; // 距離の 2 乗
    vec2 best = vec2(0.0);
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            const ivec2 step_offset = ivec2(x, y) * stride;
            const ivec2 neighbor = texel + step_offset;
            if (any(lessThan(neighbor, ivec2(0))) || any(greaterThanEqual(neighbor, size))) {
                continue;
            }
            const vec2 encoded = texelFetch(previous_offsets, neighbor, 0).rg;
            if (!hasSeamOffset(encoded)) {
                continue;
            }
            const ivec2 offset = step_offset + decodeSeamOffset(encoded);
            const int distance_squared = (offset.x * offset.x) + (offset.y * offset.y);
            if (distance_squared < best_distance) {
                best_distance = distance_squared;
                best = encodeSeamOffset(offset);
            }
        }
    }
    out_offset = vec4(best, 0.0, 1.0);
}
