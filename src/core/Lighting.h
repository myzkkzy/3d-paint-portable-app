#pragma once

// ビューポートのライティング（#34、ADR-028、#106、ADR-072、#107、ADR-073）。Qt・Vulkan に依存しない
//   HDRI（正距円筒の環境の画像）の光だけで、メタリック／ラフネスの PBR（glTF と同じ式。shaders/include/pbr.glsl）を照らす。
//   環境はワールドに固定し、縦の軸（+Y）のまわりに回せる（Shift ＋ 右ドラッグ）。
//   明るさは露出を掛けてから、Khronos PBR Neutral のトーンマップで 0〜1 に収める。
//   正距円筒の向きの決め方・トーンマップの式は、シェーダー（shaders/include/environment.glsl・pbr.glsl）と同じ。
//   ここの関数はテストと、CPU 側で同じ値を求めるのに使う。

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <vector>

namespace ppa3d::core {

/// 環境の画像（正距円筒。幅は高さの 2 倍が普通）。画素はリニアの放射輝度（RGB）で、0 行目が真上（+Y）。
/// 列は、左端（u = 0）の +Z から右へ −X → −Z（中央）→ +X と回る（environmentUv）
struct EnvironmentImage
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    /// width × height 個（行ごと、上の行から）
    std::vector<glm::vec3> pixels;
};

/// 大きさがあり、画素の数が合っているか
[[nodiscard]] bool isValid(const EnvironmentImage& image) noexcept;

/// どの向きからも radiance の光が来る、一様な環境（同梱の HDRI を読めなかったとき・テストで使う）
[[nodiscard]] EnvironmentImage makeUniformEnvironment(const glm::vec3& radiance);

/// 同梱の HDRI を読めなかったときの一様な環境の明るさ（同梱の HDRI の平均に近い値）
inline constexpr float kFallbackEnvironmentRadiance = 0.8F;

/// 露出（明るさに掛ける倍率。トーンマップの前に掛ける）。今は固定
inline constexpr float kExposure = 1.0F;

/// Shift ＋ 右ドラッグで、横に 1 ピクセル動かしたときに環境を回す角度（ラジアン。約 630 ピクセルで 1 回り）
inline constexpr float kEnvironmentRotationPerPixel = 0.01F;

/// 角度を −π より大きく π 以下に収める（回し続けても値が大きくならないように）
[[nodiscard]] float wrapEnvironmentRotation(float radians) noexcept;

/// ワールドの向き（長さ 1）を、rotation だけ回した環境の画像の UV（0〜1）にする。
/// 環境を rotation だけ回すと、ワールドの向き d には、回す前の環境で d を −rotation 回した向きの光が来る
[[nodiscard]] glm::vec2 environmentUv(const glm::vec3& direction, float rotation);

/// Khronos PBR Neutral のトーンマップ（リニアの色 → 0〜1 のリニアの色）。
/// 0.76 より暗い色は、ほぼそのまま（黒に近い所だけ少し下げる）。明るい所を、色合いを保って 1 に寄せる
[[nodiscard]] glm::vec3 toneMapPbrNeutral(const glm::vec3& color);

} // namespace ppa3d::core
