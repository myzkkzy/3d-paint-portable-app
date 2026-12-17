// メタリック／ラフネスの PBR（#106、F-26、ADR-072）。式は glTF 2.0 の仕様（付録 B）と同じ
//   鏡面反射：GGX（Trowbridge-Reitz）の分布 D × height-correlated Smith の遮蔽 V × Schlick の Fresnel F
//   拡散反射：Lambert に (1 − F) を掛ける。色は baseColor を metallic で黒へ寄せたもの
//   alpha = roughness²。F0 は非金属 0.04、金属は baseColor
//   値はすべてリニア。光は平行光源 1 つと一様な環境光（HDRI の IBL は #107）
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

// 平行光源の反射。to_light は表面から光源へ向かう向き（長さ 1）。
// intensity は、光に正対する白い非金属の面の拡散反射の明るさ（照度はその π 倍。core::ViewLighting）
vec3 directLight(PbrSurface surface, vec3 to_light, float intensity)
{
    const float n_dot_l = dot(surface.normal, to_light);
    if (n_dot_l <= 0.0) {
        return vec3(0.0);
    }
    const vec3 half_vector = normalize(to_light + surface.toView);
    const float n_dot_v = max(dot(surface.normal, surface.toView), kMinCosine);
    const float n_dot_h = max(dot(surface.normal, half_vector), 0.0);
    const float v_dot_h = max(dot(surface.toView, half_vector), 0.0);
    const float alpha = surfaceAlpha(surface);
    const float alpha2 = alpha * alpha;

    const vec3 fresnel = fresnelSchlick(surfaceF0(surface), v_dot_h);
    const vec3 diffuse = (vec3(1.0) - fresnel) * surfaceDiffuseColor(surface) / kPi;
    const vec3 specular = fresnel * distributionGgx(n_dot_h, alpha2)
                          * visibilitySmithGgx(n_dot_l, n_dot_v, alpha2);
    return (diffuse + specular) * (kPi * intensity * n_dot_l);
}

// 一様な環境光（明るさ radiance）の反射。鏡面反射は、半球で積分した BRDF を LUT の代わりに
// 近似式で求める（Karis, "Physically Based Shading on Mobile", 2014）
vec3 ambientLight(PbrSurface surface, float radiance)
{
    const float n_dot_v = max(dot(surface.normal, surface.toView), kMinCosine);
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    const vec4 r = (max(surface.roughness, kMinRoughness) * c0) + c1;
    const float a004 = (min(r.x * r.x, exp2(-9.28 * n_dot_v)) * r.x) + r.y;
    const vec2 scale_bias = (vec2(-1.04, 1.04) * a004) + r.zw;
    const vec3 specular = (surfaceF0(surface) * scale_bias.x) + scale_bias.y;
    return (surfaceDiffuseColor(surface) + specular) * radiance;
}

#endif
