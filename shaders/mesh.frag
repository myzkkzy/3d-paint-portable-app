#version 460
#extension GL_GOOGLE_include_directive : require
// メッシュ（#34、#81、ADR-028、ADR-043）。マテリアルの合成のテクスチャ（ペイントしたベースカラー・ラフネス・
//   メタリック）を、メタリック／ラフネスの PBR（#106、ADR-072。pbr.glsl）で、HDRI の環境光（IBL）だけで照らす
//   （#107、ADR-073）。環境はワールドに固定し、縦の軸のまわりに回せる。前計算は render/EnvironmentLighting
//   法線チャンネルの合成に、高さの合成から作った法線（#108、ADR-074。height_normal.glsl）を法線用の式で重ね、
//   タンジェント空間で面の法線を傾ける（#109、ADR-075。normal_blend.glsl）
//   計算はリニアで行い、露出を掛けて Khronos PBR Neutral でトーンマップしてから、swapchain の sRGB 形式が
//   書き込み時に sRGB に戻す（ADR-012）
//   1 チャンネルの表示（#105、ADR-071）では陰を付けず、テクスチャに入っている値をそのまま画面の値にする
//   （ラフネス 0.5 は 128 の灰色、法線は高さも重ねた最終的な法線マップの色）
//   ブラシカーソル（#80、ADR-042）：画面上の円（ブラシが当たる範囲。ADR-009）の輪を、モデルの表面にだけ重ねる

layout(set = 0, binding = 0) uniform FrameUniforms
{
    mat4 viewProjection;
    // 環境光。x・y：環境を回す角度の cos・sin、z：露出、w：鏡面反射の環境の最後の段（ラフネス 1）
    vec4 environment;
    // ブラシカーソル（物理ピクセル。左上が原点）。xy：中心、z：半径、w：線の太さ（0 なら描かない）
    vec4 brushCursor;
    // x：表示（0 ならマテリアル、1〜5 なら core::Channel の値 + 1 のチャンネルだけ）
    vec4 display;
    // xyz：カメラの位置（ワールド座標）。w は使わない
    vec4 cameraPosition;
}
frame;

#include "color.glsl"
#include "environment.glsl"
#include "height_normal.glsl"
#include "normal_blend.glsl"
#include "pbr.glsl"

// 描く区分（Submesh）のマテリアルの、チャンネルごとの合成のテクスチャ（render/PaintTextures.h。core::Channel の順）。
//   ベースカラーは sRGB の形式なので、読むとリニアになる（ADR-012）。マテリアルの基本色は合成の始めに入っているので、
//   ここでは掛けない。ラフネス・メタリック・高さは R に値がある。法線は 0〜1 に詰めた向き
layout(set = 1, binding = 0) uniform sampler2D base_color_texture;
layout(set = 1, binding = 1) uniform sampler2D roughness_texture;
layout(set = 1, binding = 2) uniform sampler2D metallic_texture;
layout(set = 1, binding = 3) uniform sampler2D height_texture;
layout(set = 1, binding = 4) uniform sampler2D normal_texture;

// 環境光（render/EnvironmentLighting.h。正距円筒）。
//   鏡面反射の環境（段ごとにラフネスに合わせてぼかしたもの）・拡散反射の環境・BRDF の表（N·V × ラフネス）
layout(set = 2, binding = 0) uniform sampler2D specular_environment;
layout(set = 2, binding = 1) uniform sampler2D diffuse_environment;
layout(set = 2, binding = 2) uniform sampler2D brdf_table;

// 描く区分ごとの値（render/MeshRenderer.cpp の MaterialConstants）
layout(push_constant) uniform MaterialConstants
{
    // x：高さから作る法線の深さ（高さの差 1.0 が UV の何単位の深さか。0 なら平ら）
    vec4 height;
}
material;

// frame.display.x の値
const int kDisplayMaterial = 0;
const int kDisplayBaseColor = 1;
const int kDisplayRoughness = 2;
const int kDisplayMetallic = 3;
const int kDisplayHeight = 4;
const int kDisplayNormal = 5;

layout(location = 0) in vec3 in_normal;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec3 in_position;
layout(location = 3) in vec4 in_tangent;

layout(location = 0) out vec4 out_color;

// 輪の色（リニア）。白い線を暗い縁で囲み、明るい面でも暗い面でも見えるようにする
const vec3 kCursorLineColor = vec3(1.0);
const vec3 kCursorEdgeColor = vec3(0.0);
const float kCursorEdgeOpacity = 0.6;

// 輪の線と縁の濃さ（0〜1）を color に重ねる
vec3 drawBrushCursor(vec3 color)
{
    const float line_width = frame.brushCursor.w;
    if (line_width <= 0.0) {
        return color;
    }
    // 円周からの距離（ピクセル）。1 ピクセルかけてぼかし、輪郭のギザギザを抑える
    const float distance_to_ring = abs(length(gl_FragCoord.xy - frame.brushCursor.xy)
                                       - frame.brushCursor.z);
    const float half_width = line_width * 0.5;
    const float line = 1.0 - smoothstep(half_width - 0.5, half_width + 0.5, distance_to_ring);
    const float edge = 1.0
                       - smoothstep(half_width + line_width - 0.5,
                                    half_width + line_width + 0.5,
                                    distance_to_ring);
    color = mix(color, kCursorEdgeColor, edge * kCursorEdgeOpacity);
    return mix(color, kCursorLineColor, line);
}

// タンジェントが法線とほぼ平行なとき（仮のタンジェント）は、法線を傾けない
const float kMinTangentLength = 1.0e-4;

// 最終的なタンジェント空間の法線：法線チャンネルの合成に、高さから作った法線を重ねる（ADR-013）
vec3 finalTangentNormal()
{
    const vec3 painted = unpackNormal(texture(normal_texture, in_uv).rgb);
    const float depth = material.height.x;
    if (depth <= 0.0) {
        return painted;
    }
    return blendNormals(painted, heightToTangentNormal(height_texture, in_uv, depth));
}

// 面の法線 normal を、タンジェント空間の法線で傾ける
vec3 applyTangentNormal(vec3 normal)
{
    // 補間でずれたタンジェントを、法線に直交させる（Gram-Schmidt）
    const vec3 tangent = in_tangent.xyz - (normal * dot(normal, in_tangent.xyz));
    const float tangent_length = length(tangent);
    if (tangent_length < kMinTangentLength) {
        return normal;
    }
    const vec3 unit_tangent = tangent / tangent_length;
    const vec3 bitangent = (in_tangent.w < 0.0 ? -1.0 : 1.0) * cross(normal, unit_tangent);
    const vec3 local = finalTangentNormal();
    return normalize((unit_tangent * local.x) + (bitangent * local.y) + (normal * local.z));
}

// 1 チャンネルだけの表示の色（リニア）。テクスチャの値が、そのまま画面の値になるようにする
vec3 channelColor(int display)
{
    if (display == kDisplayBaseColor) {
        return texture(base_color_texture, in_uv).rgb;
    }
    if (display == kDisplayNormal) {
        return srgbToLinear(packNormal(finalTangentNormal()));
    }
    float value = 0.0;
    if (display == kDisplayRoughness) {
        value = texture(roughness_texture, in_uv).r;
    } else if (display == kDisplayMetallic) {
        value = texture(metallic_texture, in_uv).r;
    } else {
        value = texture(height_texture, in_uv).r;
    }
    return vec3(srgbToLinear(value));
}

void main()
{
    const int display = int(frame.display.x + 0.5);
    if (display != kDisplayMaterial) {
        out_color = vec4(drawBrushCursor(channelColor(display)), 1.0);
        return;
    }
    // 補間で長さが 1 でなくなるので正規化する。裏から見ている面（背面カリングを切ったとき）は法線を返す
    vec3 normal = normalize(in_normal);
    if (!gl_FrontFacing) {
        normal = -normal;
    }
    normal = applyTangentNormal(normal);
    const vec4 base_color = texture(base_color_texture, in_uv);
    PbrSurface surface;
    surface.baseColor = base_color.rgb;
    surface.metallic = clamp(texture(metallic_texture, in_uv).r, 0.0, 1.0);
    surface.roughness = clamp(texture(roughness_texture, in_uv).r, 0.0, 1.0);
    surface.normal = normal;
    surface.toView = normalize(frame.cameraPosition.xyz - in_position);

    const vec2 rotation = frame.environment.xy;
    const vec3 reflected = reflect(-surface.toView, normal);
    const vec3 diffuse_radiance = sampleEquirect(diffuse_environment,
                                                 toEnvironment(normal, rotation),
                                                 0.0);
    const vec3 specular_radiance = sampleEquirect(specular_environment,
                                                  toEnvironment(reflected, rotation),
                                                  surface.roughness * frame.environment.w);
    const float n_dot_v = clamp(dot(normal, surface.toView), kMinCosine, 1.0);
    const vec2 brdf = texture(brdf_table, vec2(n_dot_v, surface.roughness)).rg;
    const vec3 radiance = imageBasedLight(surface, diffuse_radiance, specular_radiance, brdf);
    const vec3 color = toneMapPbrNeutral(radiance * frame.environment.z);
    out_color = vec4(drawBrushCursor(color), base_color.a);
}
