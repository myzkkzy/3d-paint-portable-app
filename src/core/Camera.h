#pragma once

// 3D 表示のカメラ（#31、ADR-025）
//   座標は右手系（y が上）で、カメラは −Z の方向を向く（glm・glTF と同じ）。
//   投影は reverse-Z（近い面が深度 1、遠くほど 0。ADR-024）で、遠い面は置かない（無限遠）。
//   Vulkan の画面は y が下向きなので、投影行列の中で y を反転する。
//   オービット・パン・ズームは #33 で足す。

#include <glm/mat4x4.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>

namespace ppa3d::core {

/// 既定のカメラの位置（+Z の側から原点を見る）
inline constexpr float kDefaultCameraDistance = 5.0F;
/// 既定の縦の画角（度）
inline constexpr float kDefaultVerticalFovDegrees = 45.0F;
/// 既定の近い面までの距離
inline constexpr float kDefaultNearPlane = 0.01F;

struct Camera
{
    glm::vec3 position{0.0F, 0.0F, kDefaultCameraDistance};
    /// 注視点（画面の中央に写る）
    glm::vec3 target{0.0F, 0.0F, 0.0F};
    /// 上方向（画面の上に写る方向）
    glm::vec3 up{0.0F, 1.0F, 0.0F};
    /// 縦の画角（ラジアン）
    float verticalFov = glm::radians(kDefaultVerticalFovDegrees);
    /// 近い面までの距離（0 より大きいこと）。これより近いものは写らない
    float nearPlane = kDefaultNearPlane;
};

/// ワールド座標からカメラの座標（右手系、−Z が前）への変換
[[nodiscard]] glm::mat4 viewMatrix(const Camera& camera);

/// カメラの座標から Vulkan のクリップ座標への変換（reverse-Z・遠い面なし・y を反転）。
/// aspect は描画先の幅 ÷ 高さ（0 より大きいこと）
[[nodiscard]] glm::mat4 projectionMatrix(const Camera& camera, float aspect);

/// projectionMatrix(camera, aspect) * viewMatrix(camera)
[[nodiscard]] glm::mat4 viewProjectionMatrix(const Camera& camera, float aspect);

} // namespace ppa3d::core
