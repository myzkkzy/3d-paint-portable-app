#include "core/Lighting.h"

#include "core/Camera.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace ppa3d::core {

namespace {

/// 光源の向きのカメラの座標での割合（後ろ 1 に対して、上へ・左へどれだけ傾けるか）
constexpr float kLightUpRatio = 0.6F;
constexpr float kLightLeftRatio = 0.4F;

} // namespace

ViewLighting viewLighting(const Camera& camera)
{
    // カメラの前・右・上（カメラの位置と注視点が同じなどで決まらなければ、既定の向きにする）
    const glm::vec3 offset = camera.target - camera.position;
    const glm::vec3 side = glm::cross(offset, camera.up);
    if (glm::dot(offset, offset) <= 0.0F || glm::dot(side, side) <= 0.0F) {
        return ViewLighting{.ambient = kAmbientIntensity, .directional = kDirectionalIntensity};
    }
    const glm::vec3 forward = glm::normalize(offset);
    const glm::vec3 right = glm::normalize(side);
    const glm::vec3 screen_up = glm::cross(right, forward);
    // カメラの後ろ（表面から見てカメラの側）を基本に、少し左上へ傾ける
    const glm::vec3 to_light = -forward + (screen_up * kLightUpRatio) - (right * kLightLeftRatio);
    return ViewLighting{.directionToLight = glm::normalize(to_light),
                        .ambient = kAmbientIntensity,
                        .directional = kDirectionalIntensity};
}

} // namespace ppa3d::core
