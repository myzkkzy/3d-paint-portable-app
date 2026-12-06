#version 460
// レイヤーの合成（#81、#82、ADR-043、ADR-044）。レイヤーのテクスチャを不透明度を掛けて出す。
//   重ねる計算（色：src × a + dst × (1 − a)、不透明度：a + dst × (1 − a)）はパイプラインの混ぜ方で行う。
//   合成先が sRGB の形式なので、混ぜる計算はリニアで行われる（ADR-012）。
//   塗っている最中のレイヤーは、ストロークのマスク × ストロークの不透明度でストロークの色を上に重ねてから出す。
//   塗り終わったとき、同じ計算で（不透明度 1・上書きで）レイヤーに書き込む

// 重ねるレイヤーのチャンネルのテクスチャ（合成先と同じ大きさ）
layout(set = 0, binding = 0) uniform sampler2D layer_texture;
// ストロークのマスク（塗っていないレイヤーは 0 の 1×1）
layout(set = 0, binding = 1) uniform sampler2D stroke_mask;

// レイヤーごとの設定（render/PaintTextures.cpp の LayerConstants）
layout(push_constant) uniform LayerConstants
{
    // x：レイヤーの不透明度（0〜1）
    vec4 opacity;
    // rgb：ストロークの色（リニア）、a：ストロークの不透明度（塗っていなければ 0）
    vec4 stroke;
}
layer;

layout(location = 0) in vec2 in_uv;

layout(location = 0) out vec4 out_color;

void main()
{
    const vec4 texel = texture(layer_texture, in_uv);
    // レイヤーの色（不透明度付き）の上に、ストロークの色を重ねる（どちらも乗算していない不透明度）
    const float stroke_alpha = texture(stroke_mask, in_uv).r * layer.stroke.a;
    const float alpha = stroke_alpha + (texel.a * (1.0 - stroke_alpha));
    const vec3 color = alpha > 0.0
                           ? ((layer.stroke.rgb * stroke_alpha)
                              + (texel.rgb * texel.a * (1.0 - stroke_alpha)))
                                 / alpha
                           : vec3(0.0);
    out_color = vec4(color, alpha * layer.opacity.x);
}
