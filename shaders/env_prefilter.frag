#version 460
#extension GL_GOOGLE_include_directive : require
// 鏡面反射の環境の前計算（#107、ADR-073）。HDRI を、ラフネスに合わせて GGX の分布でぼかす
//   ミップマップの段ごとに 1 回描く（段 i のラフネスは i ÷ (段の数 − 1)）。出力は正距円筒
//   反射の向きと視線と法線を同じにする近似（Karis 2013）。向きは GGX の分布に従って選び、
//   1 つの向きが受け持つ立体角に合わせて元の HDRI のミップマップの段を選ぶ（filtered importance sampling。
//   Colbert & Křivánek, GPU Gems 3, 20 章）。少ない数の向きでも、明るい光源の粒が出にくい
//   ラフネス 0 の段は、ぼかさずに写す

#include "environment.glsl"
#include "ibl_sampling.glsl"

layout(set = 0, binding = 0) uniform sampler2D source_texture;

layout(push_constant) uniform Parameters
{
    // x：ラフネス、y：向きの数、z・w：元の HDRI の 0 段目の幅・高さ
    vec4 values;
}
parameters;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

void main()
{
    const vec3 normal = equirectDirection(in_uv);
    const float roughness = parameters.values.x;
    if (roughness <= 0.0) {
        out_color = vec4(sampleEquirect(source_texture, normal, 0.0), 1.0);
        return;
    }
    const float alpha = max(roughness, kMinRoughness) * max(roughness, kMinRoughness);
    const float alpha2 = alpha * alpha;
    const uint count = uint(parameters.values.y);
    const float max_lod = float(textureQueryLevels(source_texture) - 1);
    // 元の HDRI の 1 画素の立体角（sin θ を掛ける前）
    const float texel_solid_angle = (2.0 * kPi / parameters.values.z) * (kPi / parameters.values.w);

    vec3 sum = vec3(0.0);
    float weight = 0.0;
    for (uint i = 0U; i < count; ++i) {
        const vec3 half_vector = importanceSampleGgx(hammersley(i, count), normal, alpha);
        const float n_dot_h = max(dot(normal, half_vector), 0.0);
        const vec3 to_light = normalize((2.0 * n_dot_h * half_vector) - normal);
        const float n_dot_l = dot(normal, to_light);
        if (n_dot_l <= 0.0) {
            continue;
        }
        // 視線と法線が同じなので V·H = N·H。光の向きの確率密度は D × N·H ÷ (4 V·H) = D ÷ 4
        const float density = distributionGgx(n_dot_h, alpha2) * 0.25;
        const float sample_solid_angle = 1.0 / ((float(count) * density) + kMinCosine);
        const float sin_theta = sqrt(max(1.0 - (to_light.y * to_light.y), kMinCosine));
        const float lod = clamp((0.5 * log2(sample_solid_angle / (texel_solid_angle * sin_theta)))
                                    + 1.0,
                                0.0,
                                max_lod);
        sum += sampleEquirect(source_texture, to_light, lod) * n_dot_l;
        weight += n_dot_l;
    }
    out_color = vec4(sum / max(weight, kMinCosine), 1.0);
}
