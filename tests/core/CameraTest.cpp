// カメラの行列（#31、ADR-025）。reverse-Z・遠い面なし・y の反転を確かめる

#include "core/Camera.h"

#include <gtest/gtest.h>

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <cmath>

namespace {

using ppa3d::core::Camera;
using ppa3d::core::projectionMatrix;
using ppa3d::core::viewMatrix;
using ppa3d::core::viewProjectionMatrix;

constexpr float kTolerance = 1e-5F;
constexpr float kAspect = 16.0F / 9.0F;

/// クリップ座標を w で割った正規化デバイス座標（Vulkan：x は右、y は下、深度は 0〜1）
glm::vec3 toNdc(const glm::vec4& clip)
{
    return glm::vec3(clip) / clip.w;
}

glm::vec3 project(const Camera& camera, const glm::vec3& world)
{
    return toNdc(viewProjectionMatrix(camera, kAspect) * glm::vec4(world, 1.0F));
}

/// 正面のカメラの、原点からの距離
constexpr float kFrontDistance = 5.0F;

/// 原点を z = +5 から見るカメラ
Camera frontCamera()
{
    Camera camera;
    camera.position = {0.0F, 0.0F, kFrontDistance};
    camera.target = {0.0F, 0.0F, 0.0F};
    return camera;
}

} // namespace

TEST(CameraTest, TargetIsAtScreenCenter)
{
    const glm::vec3 position{3.0F, 2.0F, 4.0F};
    const glm::vec3 target{0.5F, -1.0F, 0.25F};
    Camera camera;
    camera.position = position;
    camera.target = target;
    const glm::vec3 ndc = project(camera, camera.target);
    EXPECT_NEAR(ndc.x, 0.0F, kTolerance);
    EXPECT_NEAR(ndc.y, 0.0F, kTolerance);
}

TEST(CameraTest, NearPlaneHasDepthOneAndFarPointsApproachZero)
{
    const Camera camera = frontCamera();
    // カメラの座標で距離 d の点の深度は near / d（reverse-Z）
    const glm::mat4 projection = projectionMatrix(camera, kAspect);
    const auto depth_at = [&](float distance) {
        return toNdc(projection * glm::vec4(0.0F, 0.0F, -distance, 1.0F)).z;
    };
    EXPECT_NEAR(depth_at(camera.nearPlane), 1.0F, kTolerance);
    EXPECT_NEAR(depth_at(camera.nearPlane * 2.0F), 0.5F, kTolerance);
    // 遠い面は無いので、どれだけ遠くても 0 より大きく、手前ほど大きい
    constexpr float kFar = 1.0e6F;
    EXPECT_GT(depth_at(kFar), 0.0F);
    EXPECT_GT(depth_at(1.0F), depth_at(10.0F));
}

TEST(CameraTest, UpIsTopAndRightIsRightOfScreen)
{
    const Camera camera = frontCamera();
    // Vulkan の画面は y が下向き：上にある点は y が負（画面の上側）に写る
    EXPECT_LT(project(camera, {0.0F, 1.0F, 0.0F}).y, 0.0F);
    EXPECT_GT(project(camera, {1.0F, 0.0F, 0.0F}).x, 0.0F);
}

TEST(CameraTest, FieldOfViewFillsScreenHeight)
{
    const Camera camera = frontCamera();
    // 縦の画角の端にある点は、画面の上端（y = −1）に写る
    const float half_height = kFrontDistance * std::tan(camera.verticalFov * 0.5F);
    EXPECT_NEAR(project(camera, {0.0F, half_height, 0.0F}).y, -1.0F, kTolerance);
    // 横は aspect の分だけ広い
    EXPECT_NEAR(project(camera, {half_height * kAspect, 0.0F, 0.0F}).x, 1.0F, kTolerance);
}

TEST(CameraTest, ViewMatrixLooksDownNegativeZ)
{
    const Camera camera = frontCamera();
    // カメラの座標では、注視点はカメラの前（−Z）にある
    const glm::vec4 target_in_view = viewMatrix(camera) * glm::vec4(camera.target, 1.0F);
    EXPECT_NEAR(target_in_view.z, -kFrontDistance, kTolerance);
}
