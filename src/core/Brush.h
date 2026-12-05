#pragma once

// ブラシ（#80、ADR-009、ADR-042）
//   ブラシは画面上の円で当てる（ADR-009）ので、大きさは画面の論理ピクセルの半径で持つ。
//   色・不透明度・硬さはブラシの設定パネル（#84）で足す

#include <glm/vec2.hpp>

namespace ppa3d::core {

/// ブラシの半径の範囲と既定値（論理ピクセル）
constexpr float kMinBrushRadius = 1.0F;
constexpr float kMaxBrushRadius = 500.0F;
constexpr float kDefaultBrushRadius = 25.0F;
/// [ ] で 1 段変えるときの倍率
constexpr float kBrushRadiusStep = 1.25F;

/// ブラシの設定
struct Brush
{
    /// 画面上の半径（論理ピクセル。kMinBrushRadius〜kMaxBrushRadius）
    float radius = kDefaultBrushRadius;
};

/// radius を範囲に収める
[[nodiscard]] float clampBrushRadius(float radius) noexcept;

/// brush の半径を steps 段（正で大きく、負で小さく）変えた半径。1 段で kBrushRadiusStep 倍にして
/// 整数に丸め、小さいときでも 1 段で 1 ピクセルは変える。範囲に収める
[[nodiscard]] float stepBrushRadius(const Brush& brush, int steps) noexcept;

/// 画面に描くブラシカーソル（物理ピクセル。左上が原点、y は下向き）
struct BrushCursor
{
    /// 円の中心
    glm::vec2 center{0.0F};
    /// 円の半径
    float radius = kDefaultBrushRadius;
    /// 輪の線の太さ
    float lineWidth = 1.0F;
};

} // namespace ppa3d::core
