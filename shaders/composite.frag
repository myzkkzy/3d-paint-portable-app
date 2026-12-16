#version 460
#extension GL_GOOGLE_include_directive : require
// レイヤーの合成（#81、#82、#92、ADR-043、ADR-044、ADR-056）。レイヤーの色を、重ね方に合わせた形で出す。
//   重ねる計算はパイプラインの混ぜ方（rhi::BlendState）で行う。合成先が sRGB の形式なので、
//   混ぜる計算はリニアで行われる（ADR-012）。不透明度は、どの重ね方でも a + dst × (1 − a)。
//     通常：      色 × a + dst × (1 − a)            （AlphaBlend。色と a を出す）
//     乗算：      dst × mix(1, 色, a)               （Multiply。mix(1, 色, a) を出す）
//     スクリーン：色 × a × (1 − dst) + dst          （Screen。色 × a を出す）
//     加算：      色 × a + dst                      （Additive。色 × a を出す）
//   オーバーレイは下の色で式が変わるので、composite_overlay.frag で行う。
//   塗り終わったとき、通常と同じ出力を（不透明度 1・上書きで）レイヤーに書き込む。
//   R が値・G が不透明度の形式（#104、ADR-070）では、書き込みのとき値と不透明度を R と G に戻して書く。
//   表示の合成（#105、ADR-071）では、値を 3 成分に広げたまま出し、合成先の R に混ぜる

#include "composite_layer.glsl"

layout(location = 0) out vec4 out_color;

void main()
{
    const vec4 source = layerColor();
    const int mode = int(layer.opacity.z);
    if (mode == kBlendMultiply) {
        out_color = vec4(mix(vec3(1.0), source.rgb, source.a), source.a);
    } else if (mode == kBlendScreen || mode == kBlendAdd) {
        out_color = vec4(source.rgb * source.a, source.a);
    } else if (writesValueAndAlpha()) {
        out_color = vec4(source.r, source.a, 0.0, 0.0);
    } else {
        out_color = source;
    }
}
