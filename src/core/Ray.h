#pragma once

// レイ（#79、ADR-041）
//   マウスの位置からカメラの視線に沿って飛ばす半直線。BVH で当たった面を求める（ブラシカーソル・スポイトなど）

#include "core/Camera.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace ppa3d::core {

/// 半直線 origin + t * direction（t ≥ 0）
struct Ray
{
    glm::vec3 origin{0.0F};
    /// 長さ 1 の向き
    glm::vec3 direction{0.0F, 0.0F, -1.0F};
};

/// ビューポートの位置 pixel（ピクセル。左上が原点、y は下向き）を通る、カメラの視線に沿ったレイ。
///   始点はカメラの位置。viewport_size はビューポートの幅と高さ（どちらも 0 より大きいこと）。
///   projectionMatrix(camera, 幅 ÷ 高さ) で画面に写したとき、レイの上の点は pixel に写る
[[nodiscard]] Ray viewportRay(const Camera& camera, glm::vec2 pixel, glm::vec2 viewport_size);

} // namespace ppa3d::core
