// レイヤーの合成の共通部分（#81、#82、#85、#92、ADR-043、ADR-044、ADR-047、ADR-056）。
//   composite.frag と composite_overlay.frag が読む。レイヤーの色（塗っている最中ならストロークを重ねた色）と、
//   レイヤーの不透明度を掛けた不透明度を返す。
//   ラフネス・メタリック・高さは R が値・G が不透明度の形式なので、値を色の 3 成分に広げて扱う（#104、ADR-070）。
//   表示の合成先（#105、ADR-071）はレイヤーと同じ形式で、R に値を混ぜる（G は使わない）。
//   UV アイランドの外側は、一番近い内側のテクセルを読んで埋める（継ぎ目対策。レイヤーには書き込まない）

#include "seam.glsl"

// 重ねるレイヤーのチャンネルのテクスチャ（合成先と同じ大きさ）
layout(set = 0, binding = 0) uniform sampler2D layer_texture;
// ストロークのマスク（塗っていないレイヤーは 0 の 1×1）
layout(set = 0, binding = 1) uniform sampler2D stroke_mask;
// 一番近い UV アイランドのテクセルへの相対位置（表が無ければ 0 の 1×1）
layout(set = 0, binding = 2) uniform sampler2D seam_offsets;

// レイヤーごとの設定（render/PaintTextures.cpp の LayerConstants）
layout(push_constant) uniform LayerConstants
{
    // x：レイヤーの不透明度（0〜1）、y：UV アイランドの外側を埋めるなら 1、埋めないなら 0、
    // z：重ね方（kBlendNormal など。composite.frag が使う）、
    // w：0 なら RGBA、1 なら R が値・G が不透明度の形式（RG8・RG16）を読む、
    //    2 ならそれに加えて、値と不透明度を R と G に詰めて書く（塗り終わったときの書き込み）
    vec4 opacity;
    // rgb：ストロークの色（リニア。R が値の形式なら 3 成分とも値）、a：ストロークの不透明度（塗っていなければ 0）
    vec4 stroke;
}
layer;

layout(location = 0) in vec2 in_uv;

// 重ね方（render/PaintTextures.cpp の blendCode）
const int kBlendNormal = 0;
const int kBlendMultiply = 1;
const int kBlendScreen = 2;
const int kBlendAdd = 3;

// R が値・G が不透明度の形式か
bool isValueAndAlpha()
{
    return layer.opacity.w > 0.5;
}

// 値と不透明度を R と G に詰めて書くか（塗り終わったときの書き込み。表示の合成では混ぜた値を R に書く）
bool writesValueAndAlpha()
{
    return layer.opacity.w > 1.5;
}

// 読むテクセルの UV。アイランドの外側なら、一番近い内側のテクセル
vec2 sourceUv()
{
    const vec2 encoded = texture(seam_offsets, in_uv).rg;
    if (layer.opacity.y <= 0.0 || !hasSeamOffset(encoded)) {
        return in_uv;
    }
    return in_uv + (vec2(decodeSeamOffset(encoded)) / vec2(textureSize(layer_texture, 0)));
}

// レイヤーの色（リニア）と、レイヤーの不透明度を掛けた不透明度（乗算していない）
vec4 layerColor()
{
    const vec2 uv = sourceUv();
    vec4 texel = texture(layer_texture, uv);
    if (isValueAndAlpha()) {
        texel = vec4(texel.rrr, texel.g);
    }
    // レイヤーの色（不透明度付き）の上に、ストロークの色を重ねる（どちらも乗算していない不透明度）
    const float stroke_alpha = texture(stroke_mask, uv).r * layer.stroke.a;
    const float alpha = stroke_alpha + (texel.a * (1.0 - stroke_alpha));
    const vec3 color = alpha > 0.0
                           ? ((layer.stroke.rgb * stroke_alpha)
                              + (texel.rgb * texel.a * (1.0 - stroke_alpha)))
                                 / alpha
                           : vec3(0.0);
    return vec4(color, alpha * layer.opacity.x);
}
