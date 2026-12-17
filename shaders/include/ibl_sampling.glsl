// IBL の前計算で使う、GGX の分布に従う向きの選び方（#107、ADR-073）
//   向きは Hammersley の点列で決める（乱数を使わないので、毎回同じ結果になる）
#ifndef PPA3D_IBL_SAMPLING_GLSL
#define PPA3D_IBL_SAMPLING_GLSL

#include "pbr.glsl"

// count 個の点列の i 番目（0〜1 の 2 つの値）
vec2 hammersley(uint i, uint count)
{
    const float kInverseTwoTo32 = 2.3283064365386963e-10;
    return vec2(float(i) / float(count), float(bitfieldReverse(i)) * kInverseTwoTo32);
}

// GGX の分布（alpha）に従う、法線 normal のまわりの半分ベクトル（長さ 1）
vec3 importanceSampleGgx(vec2 point, vec3 normal, float alpha)
{
    const float alpha2 = alpha * alpha;
    const float phi = 2.0 * kPi * point.x;
    const float cos_theta = sqrt((1.0 - point.y) / (1.0 + ((alpha2 - 1.0) * point.y)));
    const float sin_theta = sqrt(max(1.0 - (cos_theta * cos_theta), 0.0));
    const vec3 local = vec3(cos(phi) * sin_theta, sin(phi) * sin_theta, cos_theta);
    // 法線を z 軸にした座標から、ワールドの向きにする
    const vec3 up = abs(normal.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    const vec3 tangent = normalize(cross(up, normal));
    const vec3 bitangent = cross(normal, tangent);
    return normalize((tangent * local.x) + (bitangent * local.y) + (normal * local.z));
}

#endif
