#version 460
#extension GL_GOOGLE_include_directive : require
// オーバーレイで重ねるレイヤーの合成（#92、ADR-056）。
//   下の色（d）で式が変わる（d < 0.5 なら 2sd、それ以外は 1 − 2(1 − s)(1 − d)）ので、パイプラインの混ぜ方では
//   計算できない。直前までの合成結果を写したテクスチャを読み、混ぜた結果を上書きで出す。
//   どちらのテクスチャも sRGB の形式なので、計算はリニアで行われる（ADR-012）。
//   ラフネス・メタリック・高さ（#105、ADR-071）では、合成先も R が値なので、下の値を 3 成分に広げて読む

#include "composite_layer.glsl"

// 直前までの合成結果（合成先と同じ大きさ。render/PaintTextures の blend source）
layout(set = 1, binding = 0) uniform sampler2D blend_source;

layout(location = 0) out vec4 out_color;

vec3 overlay(vec3 source, vec3 destination)
{
    const vec3 low = 2.0 * source * destination;
    const vec3 high = 1.0 - (2.0 * (1.0 - source) * (1.0 - destination));
    return mix(low, high, step(0.5, destination));
}

void main()
{
    const vec4 source = layerColor();
    vec4 destination = texture(blend_source, in_uv);
    if (isValueAndAlpha()) {
        destination = vec4(destination.rrr, 1.0);
    }
    const vec3 blended = overlay(source.rgb, destination.rgb);
    out_color = vec4(mix(destination.rgb, blended, source.a),
                     source.a + (destination.a * (1.0 - source.a)));
}
