#pragma once

// ビューポートのライティング（#34、ADR-028、#106、ADR-072）。Qt・Vulkan に依存しない
//   平行光源 1 つ＋一様な環境光を、メタリック／ラフネスの PBR（glTF と同じ式。shaders/include/pbr.glsl）で当てる。
//   光はカメラについて回る（ヘッドライト）ので、どの向きから見ても見えている面が暗くならず、
//   面の向きの違いで形が分かる。環境光は HDRI の IBL（#107）で置き換える。

#include "core/Camera.h"

#include <glm/vec3.hpp>

namespace ppa3d::core {

struct ViewLighting
{
    /// 表面から光源へ向かう向き（ワールド座標、長さ 1）
    glm::vec3 directionToLight{0.0F, 0.0F, 1.0F};
    /// 一様な環境光の明るさ（放射輝度）。光の当たらない白い非金属の面が、この明るさになる
    float ambient = 0.0F;
    /// 平行光源の強さ。光に正対する白い非金属の面の拡散反射が、この明るさになる
    /// （照度は π 倍。シェーダーで BRDF に掛ける）
    float directional = 0.0F;
};

/// 環境光と平行光源の強さ。足して 1（光に正対する白い非金属の面の拡散反射が、基本色そのものの明るさになる）
inline constexpr float kAmbientIntensity = 0.3F;
inline constexpr float kDirectionalIntensity = 1.0F - kAmbientIntensity;

/// camera から見たときのライティング。光はカメラの左上・後ろから当たる
[[nodiscard]] ViewLighting viewLighting(const Camera& camera);

} // namespace ppa3d::core
