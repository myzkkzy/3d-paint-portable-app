#version 460
// レイヤーの合成（#81、ADR-043）。レイヤーのテクスチャを不透明度を掛けて出す。
//   重ねる計算（色：src × a + dst × (1 − a)、不透明度：a + dst × (1 − a)）はパイプラインの混ぜ方で行う。
//   合成先が sRGB の形式なので、混ぜる計算はリニアで行われる（ADR-012）

// 重ねるレイヤーのチャンネルのテクスチャ（合成先と同じ大きさ）
layout(set = 0, binding = 0) uniform sampler2D layer_texture;

// レイヤーごとの設定（render/PaintTextures.cpp の LayerConstants）
layout(push_constant) uniform LayerConstants
{
    // x：レイヤーの不透明度（0〜1）
    vec4 opacity;
}
layer;

layout(location = 0) in vec2 in_uv;

layout(location = 0) out vec4 out_color;

void main()
{
    const vec4 texel = texture(layer_texture, in_uv);
    out_color = vec4(texel.rgb, texel.a * layer.opacity.x);
}
