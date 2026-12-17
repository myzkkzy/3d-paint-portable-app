// ビューポートのライティング（#34、ADR-028、ADR-072）。光はカメラの左上・後ろから当たる

#include "core/Lighting.h"
#include "core/Camera.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace {

using ppa3d::core::Camera;
using ppa3d::core::ViewLighting;

constexpr float kTolerance = 1e-5F;

Camera cameraAt(const glm::vec3& position)
{
    Camera camera;
    camera.position = position;
    camera.target = glm::vec3(0.0F);
    return camera;
}

} // namespace

TEST(LightingTest, LightComesFromBehindUpperLeftOfCamera)
{
    // +Z から原点を見るカメラ：右は +X、上は +Y、後ろ（カメラの側）は +Z
    const ViewLighting lighting = ppa3d::core::viewLighting(cameraAt({0.0F, 0.0F, 5.0F}));
    EXPECT_NEAR(glm::length(lighting.directionToLight), 1.0F, kTolerance);
    EXPECT_GT(lighting.directionToLight.z, 0.0F); // カメラの側から
    EXPECT_GT(lighting.directionToLight.y, 0.0F); // 上から
    EXPECT_LT(lighting.directionToLight.x, 0.0F); // 左から
    // カメラに向いた面がいちばん明るい面に近い（光は正面から大きく外れない）
    EXPECT_GT(lighting.directionToLight.z, lighting.directionToLight.y);
}

TEST(LightingTest, LightFollowsCamera)
{
    // カメラを −X の側へ回り込ませると、光も −X の側から当たる
    const ViewLighting lighting = ppa3d::core::viewLighting(cameraAt({-5.0F, 0.0F, 0.0F}));
    EXPECT_LT(lighting.directionToLight.x, 0.0F);
    EXPECT_GT(lighting.directionToLight.y, 0.0F);
}

TEST(LightingTest, IntensitiesAddUpToOne)
{
    const ViewLighting lighting = ppa3d::core::viewLighting(Camera{});
    EXPECT_GT(lighting.ambient, 0.0F);
    EXPECT_GT(lighting.directional, lighting.ambient);
    EXPECT_NEAR(lighting.ambient + lighting.directional, 1.0F, kTolerance);
}

TEST(LightingTest, DegenerateCameraStillHasUnitLight)
{
    // 位置と注視点が同じ・視線が上方向と平行：向きが決まらないので既定の向きにする
    const ViewLighting same = ppa3d::core::viewLighting(cameraAt(glm::vec3(0.0F)));
    EXPECT_NEAR(glm::length(same.directionToLight), 1.0F, kTolerance);
    const ViewLighting straight_down = ppa3d::core::viewLighting(cameraAt({0.0F, 5.0F, 0.0F}));
    EXPECT_NEAR(glm::length(straight_down.directionToLight), 1.0F, kTolerance);
}
