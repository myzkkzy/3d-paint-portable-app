#version 460
#extension GL_GOOGLE_include_directive : require
// 拡散反射の環境の前計算（#107、ADR-073）。法線の向きごとに、半球から来る光を余弦の重みで足し合わせる
//   元の HDRI を、縮小した段（columns × rows 画素）の画素ごとに 1 回ずつ読んで足す（すべての向きを使う）。
//   出力は放射照度を π で割ったもの（白い Lambert の面の明るさ）。一様な明るさ L の環境なら L になる

#include "environment.glsl"

layout(set = 0, binding = 0) uniform sampler2D source_texture;

layout(push_constant) uniform Parameters
{
    // x：読む段、y・z：その段の幅（columns）・高さ（rows）
    vec4 values;
}
parameters;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

void main()
{
    const vec3 normal = equirectDirection(in_uv);
    const float lod = parameters.values.x;
    const int columns = int(parameters.values.y);
    const int rows = int(parameters.values.z);

    vec3 sum = vec3(0.0);
    for (int row = 0; row < rows; ++row) {
        const float v_coord = (float(row) + 0.5) / float(rows);
        const float sin_theta = sin(v_coord * kPi);
        for (int column = 0; column < columns; ++column) {
            const vec2 uv = vec2((float(column) + 0.5) / float(columns), v_coord);
            const float cosine = dot(normal, equirectDirection(uv));
            if (cosine > 0.0) {
                sum += textureLod(source_texture, uv, lod).rgb * (cosine * sin_theta);
            }
        }
    }
    // 1 画素の立体角は (2π ÷ columns)(π ÷ rows) sin θ。放射照度を π で割る
    const float solid_angle = (2.0 * kPi / float(columns)) * (kPi / float(rows));
    out_color = vec4(sum * (solid_angle / kPi), 1.0);
}
