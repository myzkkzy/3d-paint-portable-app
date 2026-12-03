// 注視点のまわりを回るカメラ（#33、ADR-027）。画面上の写り方で操作を確かめる

#include "core/OrbitCamera.h"
#include "core/Bounds.h"
#include "core/Camera.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cmath>
#include <string>

namespace {

using ppa3d::core::Bounds;
using ppa3d::core::OrbitCamera;

constexpr float kTolerance = 1e-4F;
constexpr float kAspect = 1.5F;
constexpr float kViewportHeight = 600.0F;
/// 範囲や量が大きすぎる操作（上限で止まることを確かめる）
constexpr float kHugeDegrees = 1000.0F;
constexpr float kHugeZoomSteps = 1000.0F;

/// world を画面に写した正規化デバイス座標（Vulkan：x は右、y は下が正）
glm::vec3 project(const OrbitCamera& orbit, const glm::vec3& world, float aspect = kAspect)
{
    const glm::vec4 clip = ppa3d::core::viewProjectionMatrix(orbit.camera(), aspect)
                           * glm::vec4(world, 1.0F);
    return glm::vec3(clip) / clip.w;
}

/// 箱の 8 つの角がすべて画面の中（近い面より奥）に写るか確かめる
void expectBoxOnScreen(const OrbitCamera& orbit, const Bounds& bounds, float aspect)
{
    constexpr int kCornerCount = 8;
    for (int corner = 0; corner < kCornerCount; ++corner) {
        const glm::vec3 point{(corner & 1) != 0 ? bounds.max.x : bounds.min.x,
                              (corner & 2) != 0 ? bounds.max.y : bounds.min.y,
                              (corner & 4) != 0 ? bounds.max.z : bounds.min.z};
        const glm::vec3 ndc = project(orbit, point, aspect);
        SCOPED_TRACE("aspect " + std::to_string(aspect) + ", corner " + std::to_string(corner));
        EXPECT_LE(std::abs(ndc.x), 1.0F);
        EXPECT_LE(std::abs(ndc.y), 1.0F);
        EXPECT_GT(ndc.z, 0.0F); // 近い面より奥
    }
}

} // namespace

TEST(OrbitCameraTest, StartsObliquelyAboveLookingAtTarget)
{
    const OrbitCamera orbit;
    const ppa3d::core::Camera camera = orbit.camera();
    EXPECT_GT(camera.position.y, 0.0F);
    EXPECT_GT(camera.position.x, 0.0F);
    EXPECT_GT(camera.position.z, 0.0F);
    EXPECT_NEAR(glm::length(camera.position - camera.target), orbit.distance(), kTolerance);
    const glm::vec3 center = project(orbit, orbit.target());
    EXPECT_NEAR(center.x, 0.0F, kTolerance);
    EXPECT_NEAR(center.y, 0.0F, kTolerance);
}

TEST(OrbitCameraTest, OrbitKeepsTargetAndDistance)
{
    OrbitCamera orbit;
    const float distance = orbit.distance();
    const float delta_yaw = glm::radians(70.0F);
    const float delta_pitch = glm::radians(-40.0F);
    orbit.orbit(delta_yaw, delta_pitch);
    const ppa3d::core::Camera camera = orbit.camera();
    EXPECT_NEAR(glm::length(camera.position - orbit.target()), distance, kTolerance);
    const glm::vec3 center = project(orbit, orbit.target());
    EXPECT_NEAR(center.x, 0.0F, kTolerance);
    EXPECT_NEAR(center.y, 0.0F, kTolerance);
}

TEST(OrbitCameraTest, PositiveYawMovesCameraTowardPositiveX)
{
    OrbitCamera orbit;
    orbit.setAngles(0.0F, 0.0F);
    EXPECT_NEAR(orbit.camera().position.x, 0.0F, kTolerance);
    const float quarter_turn = glm::radians(90.0F);
    orbit.orbit(quarter_turn, 0.0F);
    EXPECT_NEAR(orbit.camera().position.x, orbit.distance(), kTolerance);
}

TEST(OrbitCameraTest, ClampsPitchAndWrapsYaw)
{
    OrbitCamera orbit;
    orbit.orbit(0.0F, glm::radians(kHugeDegrees));
    EXPECT_FLOAT_EQ(orbit.pitch(), OrbitCamera::kMaxPitch);
    orbit.orbit(0.0F, glm::radians(-kHugeDegrees));
    EXPECT_FLOAT_EQ(orbit.pitch(), -OrbitCamera::kMaxPitch);

    const float three_turns_and_ten = glm::radians((3.0F * 360.0F) + 10.0F);
    orbit.setAngles(three_turns_and_ten, 0.0F);
    const float ten_degrees = glm::radians(10.0F);
    EXPECT_NEAR(orbit.yaw(), ten_degrees, kTolerance);
    const float minus_190 = glm::radians(-190.0F);
    orbit.setAngles(minus_190, 0.0F);
    const float plus_170 = glm::radians(170.0F);
    EXPECT_NEAR(orbit.yaw(), plus_170, kTolerance);
}

TEST(OrbitCameraTest, PanMovesTargetWithPointer)
{
    OrbitCamera orbit;
    const glm::vec3 point = orbit.target(); // 注視点の深さにある点
    const float delta_x = 30.0F;
    const float delta_y = 20.0F;
    orbit.pan(glm::vec2(delta_x, delta_y), kViewportHeight);
    // 点はポインタと同じだけ動く（右へ 30、下へ 20 画素。画面の幅は高さ × 縦横比）
    const glm::vec3 moved = project(orbit, point);
    EXPECT_NEAR(moved.x, 2.0F * delta_x / (kViewportHeight * kAspect), kTolerance);
    EXPECT_NEAR(moved.y, 2.0F * delta_y / kViewportHeight, kTolerance);
}

TEST(OrbitCameraTest, PanIgnoresEmptyViewport)
{
    OrbitCamera orbit;
    const glm::vec2 delta{10.0F, 10.0F};
    orbit.pan(delta, 0.0F);
    EXPECT_EQ(orbit.target(), glm::vec3(0.0F));
}

TEST(OrbitCameraTest, ZoomChangesDistanceGeometrically)
{
    OrbitCamera orbit;
    const float distance = orbit.distance();
    orbit.zoom(1.0F);
    EXPECT_NEAR(orbit.distance(), distance / OrbitCamera::kZoomStepFactor, kTolerance);
    orbit.zoom(-1.0F);
    EXPECT_NEAR(orbit.distance(), distance, kTolerance);
    // 近い面は距離に比例する
    EXPECT_NEAR(orbit.camera().nearPlane, distance * OrbitCamera::kNearPlaneRatio, kTolerance);
}

TEST(OrbitCameraTest, ZoomIsClamped)
{
    OrbitCamera orbit;
    orbit.zoom(kHugeZoomSteps);
    EXPECT_FLOAT_EQ(orbit.distance(), OrbitCamera::kMinDistance);
    orbit.zoom(-kHugeZoomSteps);
    EXPECT_FLOAT_EQ(orbit.distance(), OrbitCamera::kMaxDistance);
}

TEST(OrbitCameraTest, FrameFitsWholeBoundsOnScreen)
{
    const Bounds bounds{.min = {-3.0F, 1.0F, -0.5F}, .max = {5.0F, 2.0F, 0.5F}};
    // 縦長・横長のどちらでも、箱の 8 つの角がすべて画面に入る
    for (const float aspect : {0.5F, 2.0F}) {
        OrbitCamera orbit;
        orbit.frame(bounds, aspect);
        EXPECT_EQ(orbit.target(), glm::vec3(1.0F, 1.5F, 0.0F));
        expectBoxOnScreen(orbit, bounds, aspect);
    }
}

TEST(OrbitCameraTest, FrameHandlesPointBounds)
{
    OrbitCamera orbit;
    const glm::vec3 point{2.0F};
    orbit.frame(Bounds{.min = point, .max = point}, kAspect);
    EXPECT_EQ(orbit.target(), point);
    EXPECT_GT(orbit.distance(), 0.0F);
}
