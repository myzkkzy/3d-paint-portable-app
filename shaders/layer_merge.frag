#version 460
#extension GL_GOOGLE_include_directive : require
// 下のレイヤーとの結合（#210、ADR-064）。下のレイヤーに上のレイヤーを重ねた結果を、新しいレイヤーに上書きで書く。
//   どちらも透明な所があるので、W3C の Compositing and Blending の式（source-over と blend mode）で重ねる。
//   色は乗算していない不透明度（レイヤーと同じ）で読み書きする。テクスチャは sRGB の形式なので、計算はリニア。
//     as = 上の不透明度 × 上のレイヤーの不透明度、ab = 下の不透明度
//     ao = as + ab × (1 − as)
//     co = as × ((1 − ab) × cs + ab × B(cb, cs)) + ab × cb × (1 − as)   （乗算した色。結果は co / ao）
//   B は重ね方。下が不透明（ab = 1）なら、表示の合成（composite.frag・composite_overlay.frag）と同じ結果になる。
//   加算は表示と同じく、下が不透明なら min(1, cb + as × cs) になるよう別に計算する
//   チャンネルごとに結合する（ADR-069）。ラフネス・メタリック・高さは R が値、G が不透明度の形式なので、
//   値を色の 3 成分に広げて同じ式で計算し、R と G に戻して書く。
//   法線（ADR-075）は、不透明度をそれぞれ平らな法線との補間に直してから法線用の式で重ね、不透明なテクセルで書く
//   （片方だけを塗った所は、その法線と不透明度のまま。どちらも塗っていない所は透明のまま）

#include "normal_blend.glsl"

// 下のレイヤーと上のレイヤーの同じチャンネル（そのチャンネルが無ければ透明の 1×1）
layout(set = 0, binding = 0) uniform sampler2D lower_texture;
layout(set = 1, binding = 0) uniform sampler2D upper_texture;

// render/PaintTextures.cpp の MergeConstants
layout(push_constant) uniform MergeConstants
{
    // x：上のレイヤーの不透明度（0〜1）、y：上のレイヤーの重ね方（core::BlendMode の値）、
    // z：1 なら R が値・G が不透明度の形式（RG8・RG16）、0 なら RGBA、w：1 なら法線
    vec4 settings;
}
merge;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

// core::BlendMode の値
const int kNormal = 0;
const int kMultiply = 1;
const int kScreen = 2;
const int kOverlay = 3;
const int kAdd = 4;

// 重ね方 B(cb, cs)（加算は main で別に計算する）
vec3 blendColor(int mode, vec3 backdrop, vec3 source)
{
    if (mode == kMultiply) {
        return source * backdrop;
    }
    if (mode == kScreen) {
        return source + backdrop - (source * backdrop);
    }
    if (mode == kOverlay) {
        const vec3 low = 2.0 * source * backdrop;
        const vec3 high = 1.0 - (2.0 * (1.0 - source) * (1.0 - backdrop));
        return mix(low, high, step(0.5, backdrop));
    }
    return source;
}

// 法線の結合。不透明度は、上のレイヤーの不透明度を掛けたもの
vec4 mergeNormals(vec4 lower, vec4 upper)
{
    if (upper.a <= 0.0) {
        return lower;
    }
    if (lower.a <= 0.0) {
        return upper;
    }
    const vec3 base = fadeNormal(unpackNormal(lower.rgb), lower.a);
    const vec3 detail = fadeNormal(unpackNormal(upper.rgb), upper.a);
    return vec4(packNormal(blendNormals(base, detail)), 1.0);
}

void main()
{
    const bool value_and_alpha = merge.settings.z > 0.5;
    vec4 lower = texture(lower_texture, in_uv);
    vec4 upper = texture(upper_texture, in_uv);
    if (merge.settings.w > 0.5) {
        out_color = mergeNormals(lower, vec4(upper.rgb, upper.a * merge.settings.x));
        return;
    }
    if (value_and_alpha) {
        lower = vec4(lower.rrr, lower.g);
        upper = vec4(upper.rrr, upper.g);
    }
    const int mode = int(merge.settings.y);
    const float source_alpha = upper.a * merge.settings.x;
    const float backdrop_alpha = lower.a;
    const float alpha = source_alpha + (backdrop_alpha * (1.0 - source_alpha));
    vec3 premultiplied;
    if (mode == kAdd) {
        premultiplied = (source_alpha * (1.0 - backdrop_alpha) * upper.rgb)
                        + (backdrop_alpha * min(vec3(1.0), lower.rgb + (source_alpha * upper.rgb)));
    } else {
        const vec3 source = ((1.0 - backdrop_alpha) * upper.rgb)
                            + (backdrop_alpha * blendColor(mode, lower.rgb, upper.rgb));
        premultiplied = (source_alpha * source) + (backdrop_alpha * lower.rgb * (1.0 - source_alpha));
    }
    const vec3 color = alpha > 0.0 ? premultiplied / alpha : vec3(0.0);
    out_color = value_and_alpha ? vec4(color.r, alpha, 0.0, 0.0) : vec4(color, alpha);
}
