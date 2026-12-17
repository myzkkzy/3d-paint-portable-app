#version 460
#extension GL_GOOGLE_include_directive : require
// BRDF の表の前計算（#107、ADR-073。split sum の 2 つ目の項。Karis 2013）
//   横（u）が N·V、縦（v）がラフネス。値は、鏡面反射の反射率を F0 × A + B と書いたときの (A, B)
//   遮蔽は表示と同じ height-correlated Smith（glTF の V）。向きは GGX の分布に従って選ぶ

#include "ibl_sampling.glsl"

layout(push_constant) uniform Parameters
{
    // x：向きの数
    vec4 values;
}
parameters;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

void main()
{
    // 画素の中心で求める（u・v は 0 にも 1 にもならない）
    const float n_dot_v = in_uv.x;
    const float roughness = in_uv.y;
    const float alpha = max(roughness, kMinRoughness) * max(roughness, kMinRoughness);
    const float alpha2 = alpha * alpha;
    const vec3 normal = vec3(0.0, 0.0, 1.0);
    const vec3 to_view = vec3(sqrt(max(1.0 - (n_dot_v * n_dot_v), 0.0)), 0.0, n_dot_v);
    const uint count = uint(parameters.values.x);

    vec2 sum = vec2(0.0);
    for (uint i = 0U; i < count; ++i) {
        const vec3 half_vector = importanceSampleGgx(hammersley(i, count), normal, alpha);
        const float v_dot_h = max(dot(to_view, half_vector), 0.0);
        const vec3 to_light = (2.0 * v_dot_h * half_vector) - to_view;
        const float n_dot_l = to_light.z;
        const float n_dot_h = max(half_vector.z, kMinCosine);
        if (n_dot_l <= 0.0) {
            continue;
        }
        // BRDF × N·L ÷ 確率密度（D × N·H ÷ (4 V·H)）。D は約分で消える
        const float visibility = visibilitySmithGgx(n_dot_l, n_dot_v, alpha2) * 4.0 * n_dot_l
                                 * v_dot_h / n_dot_h;
        const float fresnel = pow(1.0 - v_dot_h, 5.0);
        sum += vec2((1.0 - fresnel) * visibility, fresnel * visibility);
    }
    out_color = vec4(sum / float(count), 0.0, 1.0);
}
