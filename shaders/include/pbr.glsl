// メタリック／ラフネスの PBR（#106、F-26、ADR-072）。式は glTF 2.0 の仕様（付録 B）と同じ
//   鏡面反射：GGX（Trowbridge-Reitz）の分布 D × height-correlated Smith の遮蔽 V × Schlick の Fresnel F
//   拡散反射：Lambert に (1 − F) を掛ける。色は baseColor を metallic で黒へ寄せたもの
//   alpha = roughness²。F0 は非金属 0.04、金属は baseColor
//   値はすべてリニア。光は HDRI の環境光だけ（IBL。#107、ADR-073）。鏡面反射は split sum
//   （ラフネスごとにぼかした環境 × BRDF の表）、拡散反射は放射照度の環境で求める
#ifndef PPA3D_PBR_GLSL
#define PPA3D_PBR_GLSL

const float kPi = 3.14159265358979;
// 非金属の正面の反射率（屈折率 1.5）
const vec3 kDielectricF0 = vec3(0.04);
// ラフネスの下限。0 だと D が無限に鋭くなり、ハイライトが画素に収まらず点滅する
const float kMinRoughness = 0.045;
// 内積の下限（0 で割らない）
const float kMinCosine = 1.0e-4;

struct PbrSurface
{
    vec3 baseColor; // リニア
    float metallic; // 0〜1
    float roughness; // 0〜1（見た目のラフネス。alpha はこの 2 乗）
    vec3 normal; // 長さ 1
    vec3 toView; // 表面からカメラへ向かう向き（長さ 1）
};

vec3 fresnelSchlick(vec3 f0, float cosine)
{
    const float k = 1.0 - cosine;
    const float k2 = k * k;
    return f0 + ((vec3(1.0) - f0) * (k2 * k2 * k));
}

// GGX の分布（alpha2 = alpha²）
float distributionGgx(float n_dot_h, float alpha2)
{
    const float d = (n_dot_h * n_dot_h * (alpha2 - 1.0)) + 1.0;
    return alpha2 / (kPi * d * d);
}

// height-correlated Smith の遮蔽を 4 N·L N·V で割ったもの（glTF の V）
float visibilitySmithGgx(float n_dot_l, float n_dot_v, float alpha2)
{
    const float view = n_dot_l * sqrt((n_dot_v * n_dot_v * (1.0 - alpha2)) + alpha2);
    const float light = n_dot_v * sqrt((n_dot_l * n_dot_l * (1.0 - alpha2)) + alpha2);
    return 0.5 / max(view + light, kMinCosine);
}

vec3 surfaceF0(PbrSurface surface)
{
    return mix(kDielectricF0, surface.baseColor, surface.metallic);
}

vec3 surfaceDiffuseColor(PbrSurface surface)
{
    return mix(surface.baseColor, vec3(0.0), surface.metallic);
}

float surfaceAlpha(PbrSurface surface)
{
    const float roughness = max(surface.roughness, kMinRoughness);
    return roughness * roughness;
}

// 環境光（IBL）の反射（split sum。Karis, "Real Shading in Unreal Engine 4", 2013）。
//   diffuse_radiance：法線の向きの放射照度を π で割ったもの（白い Lambert の面の明るさ）
//   specular_radiance：反射の向きの、ラフネスに合わせてぼかした環境
//   brdf：BRDF の表（brdf_lut.frag）の値。鏡面反射の反射率は F0 × A + B
//   拡散反射は、鏡面反射で返した分を除いて残った光で照らす（平行光源の (1 − F) と同じ考え方）
vec3 imageBasedLight(PbrSurface surface, vec3 diffuse_radiance, vec3 specular_radiance, vec2 brdf)
{
    const vec3 specular_albedo = (surfaceF0(surface) * brdf.x) + brdf.y;
    const vec3 diffuse = surfaceDiffuseColor(surface) * (vec3(1.0) - specular_albedo);
    return (diffuse * diffuse_radiance) + (specular_albedo * specular_radiance);
}

// Khronos PBR Neutral のトーンマップ（https://github.com/KhronosGroup/ToneMapping の仕様。
// core::toneMapPbrNeutral と同じ）。0.76 より暗い色はほぼそのまま、明るい所を色合いを保って 1 に寄せる
vec3 toneMapPbrNeutral(vec3 color)
{
    const float start_compression = 0.8 - 0.04;
    const float desaturation = 0.15;
    const float darkest = min(color.r, min(color.g, color.b));
    const float offset = darkest < 0.08 ? darkest - (6.25 * darkest * darkest) : 0.04;
    color -= offset;
    const float peak = max(color.r, max(color.g, color.b));
    if (peak < start_compression) {
        return color;
    }
    const float range = 1.0 - start_compression;
    const float new_peak = 1.0 - (range * range / (peak + range - start_compression));
    color *= new_peak / peak;
    const float whiten = 1.0 - (1.0 / ((desaturation * (peak - new_peak)) + 1.0));
    return mix(color, vec3(new_peak), whiten);
}

#endif
