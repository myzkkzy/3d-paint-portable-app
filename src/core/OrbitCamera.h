#pragma once

// 注視点のまわりを回るカメラ（#33、F-03、ADR-027）。Qt に依存しない
//   注視点・距離・方位角（yaw）・仰角（pitch）で位置を決め、core::Camera にして描画に渡す。
//   マウスの操作からの変換（どのボタンで何をするか）は viewport が行い、ここには画素の量だけが来る。

#include "core/Bounds.h"
#include "core/Camera.h"

#include <glm/trigonometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace ppa3d::core {

class OrbitCamera
{
public:
    /// 仰角の上限（ラジアン）。真上・真下を向くと上方向が決まらないので、少し手前で止める
    static constexpr float kMaxPitch = glm::radians(89.0F);
    /// 距離の範囲（モデルの単位）
    static constexpr float kMinDistance = 1.0e-4F;
    static constexpr float kMaxDistance = 1.0e6F;
    /// 近い面までの距離 = 距離 × この値（遠い面は無いので、近づいても遠ざかっても深度の精度が保てる）
    static constexpr float kNearPlaneRatio = 1.0e-3F;
    /// ズームの 1 段で距離を何分の 1 にするか
    static constexpr float kZoomStepFactor = 1.15F;
    /// フレーミングで、モデルを囲む球の外側に取る余白（1 で球が画面の端に接する）
    static constexpr float kFrameMargin = 1.1F;

    /// 注視点を原点、距離 5 にし、斜め上（方位 35°・仰角 25°）から見る
    OrbitCamera();

    /// 描画に使うカメラ（位置・注視点・上方向・画角・近い面）
    [[nodiscard]] Camera camera() const;

    /// 注視点のまわりを回る（ラジアン）。yaw は正で +X 側へ回り込み、pitch は正で上から見る向き
    void orbit(float delta_yaw, float delta_pitch);

    /// 画面の上で平行に動かす。pointer_delta は画素（右・下が正）で、viewport_height は画面の高さ（画素）。
    /// 注視点の深さにある点が、ポインタと同じだけ動く（ドラッグした向きにモデルが動く）
    void pan(const glm::vec2& pointer_delta, float viewport_height);

    /// 注視点へ近づく（steps が正）・遠ざかる（負）。1 段で距離が kZoomStepFactor 分の 1 になる
    void zoom(float steps);

    /// bounds の全体が画面に収まるように、注視点と距離を決める（向きは変えない）。
    /// aspect は画面の幅 ÷ 高さ
    void frame(const Bounds& bounds, float aspect);

    [[nodiscard]] const glm::vec3& target() const noexcept { return m_target; }
    [[nodiscard]] float distance() const noexcept { return m_distance; }
    [[nodiscard]] float yaw() const noexcept { return m_yaw; }
    [[nodiscard]] float pitch() const noexcept { return m_pitch; }
    [[nodiscard]] float verticalFov() const noexcept { return m_verticalFov; }

    /// 向きを直接決める（pitch は ±kMaxPitch に収める）
    void setAngles(float yaw, float pitch);

private:
    /// 注視点からカメラへ向かう長さ 1 の向き
    [[nodiscard]] glm::vec3 offsetDirection() const;

    glm::vec3 m_target{0.0F};
    float m_distance = kDefaultCameraDistance;
    float m_yaw = 0.0F;
    float m_pitch = 0.0F;
    float m_verticalFov = glm::radians(kDefaultVerticalFovDegrees);
};

} // namespace ppa3d::core
