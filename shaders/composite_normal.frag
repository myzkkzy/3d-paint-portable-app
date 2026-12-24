#version 460
#extension GL_GOOGLE_include_directive : require
// 法線のレイヤーの合成（#109、F-24、ADR-013、ADR-075）。
//   下の法線の向きに合わせて上の法線を傾ける（normal_blend.glsl の Reoriented Normal Mapping）ので、
//   パイプラインの混ぜ方では計算できない。オーバーレイ（composite_overlay.frag）と同じく、
//   直前までの合成結果を写したテクスチャを読み、結果を上書きで出す。
//   一番下の法線のレイヤーは、下が平らなので composite.frag の「通常」と同じ向きになり、これは使わない

#include "composite_layer.glsl"
#include "normal_blend.glsl"

// 直前までの合成結果（合成先と同じ大きさ。render/PaintTextures の blend source）
layout(set = 1, binding = 0) uniform sampler2D blend_source;

layout(location = 0) out vec4 out_color;

void main()
{
    const vec4 source = layerColor();
    const vec4 destination = texture(blend_source, in_uv);
    if (source.a <= 0.0) {
        out_color = destination; // 塗っていない所は、丸め直さずそのまま残す
        return;
    }
    const vec3 detail = fadeNormal(unpackNormal(source.rgb), source.a);
    out_color = vec4(packNormal(blendNormals(unpackNormal(destination.rgb), detail)), 1.0);
}
