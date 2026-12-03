#include "core/OrbitCamera.h"

#include "core/Bounds.h"
#include "core/Camera.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>

namespace ppa3d::core {

namespace {

/// 最初の向き（度）。#31 の固定のカメラ（(2, 1.5, 2.5) から原点を見る）に近い斜め上
constexpr float kInitialYawDegrees = 35.0F;
constexpr float kInitialPitchDegrees = 25.0F;

/// 大きさの無いモデル（点や平面）をフレーミングするときの、囲む球の最小の半径
constexpr float kMinFrameRadius = 1.0e-3F;

constexpr glm::vec3 kWorldUp{0.0F, 1.0F, 0.0F};

constexpr float kHalf = 0.5F;

} // namespace

OrbitCamera::OrbitCamera()
{
    setAngles(glm::radians(kInitialYawDegrees), glm::radians(kInitialPitchDegrees));
}

glm::vec3 OrbitCamera::offsetDirection() const
{
    // yaw = 0・pitch = 0 で +Z 側（カメラは −Z を向く。ADR-025）
    const float cos_pitch = std::cos(m_pitch);
    return {cos_pitch * std::sin(m_yaw), std::sin(m_pitch), cos_pitch * std::cos(m_yaw)};
}

Camera OrbitCamera::camera() const
{
    Camera camera;
    camera.position = m_target + (offsetDirection() * m_distance);
    camera.target = m_target;
    camera.up = kWorldUp;
    camera.verticalFov = m_verticalFov;
    camera.nearPlane = m_distance * kNearPlaneRatio;
    return camera;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): 方位角・仰角の順は orbit() と同じ
void OrbitCamera::setAngles(float yaw, float pitch)
{
    // yaw は −π〜π に戻しておく（回し続けても値が大きくならないように）
    constexpr float kTwoPi = glm::radians(360.0F);
    constexpr float kPi = glm::radians(180.0F);
    m_yaw = yaw - (kTwoPi * std::floor((yaw + kPi) / kTwoPi));
    m_pitch = std::clamp(pitch, -kMaxPitch, kMaxPitch);
}

void OrbitCamera::orbit(float delta_yaw, float delta_pitch)
{
    setAngles(m_yaw + delta_yaw, m_pitch + delta_pitch);
}

void OrbitCamera::pan(const glm::vec2& pointer_delta, float viewport_height)
{
    if (viewport_height <= 0.0F) {
        return;
    }
    // 注視点の深さで、画面の高さがワールドで何の長さになるか
    const float world_per_pixel = 2.0F * m_distance * std::tan(m_verticalFov * kHalf)
                                  / viewport_height;
    const glm::vec3 forward = -offsetDirection();
    const glm::vec3 right = glm::normalize(glm::cross(forward, kWorldUp));
    const glm::vec3 screen_up = glm::cross(right, forward);
    // モデルをポインタと同じ向きに動かす = カメラ（と注視点）を逆に動かす。画面の y は下が正
    m_target += ((-right * pointer_delta.x) + (screen_up * pointer_delta.y)) * world_per_pixel;
}

void OrbitCamera::zoom(float steps)
{
    m_distance = std::clamp(m_distance / std::pow(kZoomStepFactor, steps),
                            kMinDistance,
                            kMaxDistance);
}

void OrbitCamera::frame(const Bounds& bounds, float aspect)
{
    m_target = (bounds.min + bounds.max) * kHalf;
    const float radius = std::max(glm::length(bounds.max - bounds.min) * kHalf, kMinFrameRadius);
    // 縦と横の画角の狭い方に、囲む球が収まる距離
    const float half_vertical = m_verticalFov * kHalf;
    const float half_horizontal = std::atan(std::tan(half_vertical) * std::max(aspect, 0.0F));
    const float half_fov = aspect > 0.0F ? std::min(half_vertical, half_horizontal) : half_vertical;
    m_distance = std::clamp(radius * kFrameMargin / std::sin(half_fov), kMinDistance, kMaxDistance);
}

} // namespace ppa3d::core
