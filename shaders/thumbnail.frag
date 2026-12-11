#version 460
// レイヤーのサムネイル（#91、ADR-055）。レイヤーのテクスチャを小さなテクスチャに縮めて描く。
//   1 画素が覆うレイヤーの範囲を、格子状に taps × taps か所読んで平均する。1 か所で 2 × 2 テクセルを
//   textureGather で 1 つずつ読む（線形補間で読むと、不透明度を掛ける前の色が補間され、透明な黒が混ざって暗くなる）。
//   1 か所だけ読むと、縮める割合が大きいとき（4K → 64 で 64 倍）に細い線が消える。
//   色は不透明度で重み付けして平均する（透明な所の色が混ざらないように）。
//   読むテクスチャも描く先も sRGB の形式なので、平均はリニアで行われる（ADR-012）

layout(set = 0, binding = 0) uniform sampler2D layer_texture;

// render/LayerThumbnails.cpp の ThumbnailConstants
layout(push_constant) uniform ThumbnailConstants
{
    // x：1 辺の読む数（taps）、y：サムネイルの 1 辺の画素の数
    ivec4 counts;
}
constants;

layout(location = 0) in vec2 in_uv;

layout(location = 0) out vec4 out_color;

void main()
{
    const int taps = max(constants.counts.x, 1);
    const float pixel = 1.0 / float(max(constants.counts.y, 1));
    vec3 color_sum = vec3(0.0);
    float alpha_sum = 0.0;
    for (int y = 0; y < taps; ++y) {
        for (int x = 0; x < taps; ++x) {
            const vec2 offset = ((vec2(x, y) + 0.5) / float(taps)) - 0.5;
            const vec2 uv = in_uv + (offset * pixel);
            // 2 × 2 テクセルの各成分（sRGB の形式なので、リニアに変換された値）
            const vec4 red = textureGather(layer_texture, uv, 0);
            const vec4 green = textureGather(layer_texture, uv, 1);
            const vec4 blue = textureGather(layer_texture, uv, 2);
            const vec4 alpha = textureGather(layer_texture, uv, 3);
            color_sum += vec3(dot(red, alpha), dot(green, alpha), dot(blue, alpha));
            alpha_sum += dot(alpha, vec4(1.0));
        }
    }
    const float count = float(taps * taps * 4);
    out_color = alpha_sum > 0.0 ? vec4(color_sum / alpha_sum, alpha_sum / count) : vec4(0.0);
}
