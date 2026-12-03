#pragma once

// ビューポートの簡単なライティング（#34、ADR-028）。Qt・Vulkan に依存しない
//   平行光源 1 つ＋環境光の拡散反射（Lambert）。光はカメラについて回る（ヘッドライト）ので、
//   どの向きから見ても見えている面が暗くならず、面の向きの違いで形が分かる。
//   PBR のシェーディングと HDRI の環境光は M6（F-26）で置き換える。

#include "core/Camera.h"

#include <glm/vec3.hpp>

namespace ppa3d::core {

struct ViewLighting
{
    /// 表面から光源へ向かう向き（ワールド座標、長さ 1）
    glm::vec3 directionToLight{0.0F, 0.0F, 1.0F};
    /// 環境光の強さ（光の当たらない面の明るさ。基本色に掛ける）
    float ambient = 0.0F;
    /// 平行光源の強さ（光に正対する面で ambient + diffuse になる）
    float diffuse = 0.0F;
};

/// 環境光と平行光源の強さ。足して 1（光に正対する面が基本色そのものの明るさになる）
inline constexpr float kAmbientIntensity = 0.3F;
inline constexpr float kDiffuseIntensity = 1.0F - kAmbientIntensity;

/// camera から見たときのライティング。光はカメラの左上・後ろから当たる
[[nodiscard]] ViewLighting viewLighting(const Camera& camera);

} // namespace ppa3d::core
