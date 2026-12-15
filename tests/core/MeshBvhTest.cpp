// BVH とレイキャスト（#79、ADR-041）

#include "core/MeshBvh.h"

#include "core/Camera.h"
#include "core/Mesh.h"
#include "core/Primitives.h"
#include "core/Ray.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace {

using ppa3d::core::Camera;
using ppa3d::core::describeHit;
using ppa3d::core::makeCubeModel;
using ppa3d::core::Mesh;
using ppa3d::core::MeshBvh;
using ppa3d::core::Model;
using ppa3d::core::Ray;
using ppa3d::core::RaycastOptions;
using ppa3d::core::RayHit;
using ppa3d::core::SurfacePoint;
using ppa3d::core::viewportRay;
using ppa3d::core::viewProjectionMatrix;

constexpr float kTolerance = 1e-5F;
constexpr float kQuarter = 0.25F;
constexpr glm::vec3 kDown{0.0F, 0.0F, -1.0F};
constexpr glm::vec3 kUp{0.0F, 0.0F, 1.0F};

/// z = 0 の三角形 1 枚（+Z から見て反時計回り。UV は位置の xy と同じ）
Mesh oneTriangle()
{
    Mesh mesh;
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    mesh.normals = {kUp, kUp, kUp};
    mesh.uvs = {{0, 0}, {1, 0}, {0, 1}};
    mesh.indices = {0, 1, 2};
    return mesh;
}

/// 三角形 1 枚ずつの BVH（全部の三角形を調べる比較用）
std::vector<MeshBvh> singleTriangleBvhs(const Mesh& mesh)
{
    std::vector<MeshBvh> singles;
    for (std::size_t base = 0; base < mesh.indices.size(); base += 3) {
        Mesh single;
        single.positions = {mesh.positions.at(mesh.indices.at(base)),
                            mesh.positions.at(mesh.indices.at(base + 1)),
                            mesh.positions.at(mesh.indices.at(base + 2))};
        single.normals = {kUp, kUp, kUp};
        single.indices = {0, 1, 2};
        singles.emplace_back(single);
    }
    return singles;
}

/// 全部の三角形を調べて、いちばん近い当たりの距離を求める（BVH と比べる）
std::optional<float> bruteForce(const std::vector<MeshBvh>& singles, const Ray& ray)
{
    std::optional<float> best;
    for (const MeshBvh& single : singles) {
        const auto hit = single.raycast(ray);
        if (hit && (!best || hit->distance < *best)) {
            best = hit->distance;
        }
    }
    return best;
}

/// UV 球の分け方
struct SphereDivisions
{
    std::uint32_t rings = 0;
    std::uint32_t segments = 0;
};

/// 中心が原点・半径 1 の UV 球（rings × segments × 2 個の三角形）
Mesh uvSphere(SphereDivisions divisions)
{
    Mesh mesh;
    const auto rings = static_cast<float>(divisions.rings);
    const auto segments = static_cast<float>(divisions.segments);
    for (std::uint32_t ring = 0; ring <= divisions.rings; ++ring) {
        const float theta = glm::pi<float>() * static_cast<float>(ring) / rings;
        for (std::uint32_t segment = 0; segment <= divisions.segments; ++segment) {
            const float phi = glm::two_pi<float>() * static_cast<float>(segment) / segments;
            const glm::vec3 point{std::sin(theta) * std::cos(phi),
                                  std::cos(theta),
                                  std::sin(theta) * std::sin(phi)};
            mesh.positions.push_back(point);
            mesh.normals.push_back(point);
        }
    }
    const std::uint32_t row = divisions.segments + 1;
    for (std::uint32_t ring = 0; ring < divisions.rings; ++ring) {
        for (std::uint32_t segment = 0; segment < divisions.segments; ++segment) {
            const std::uint32_t top = (ring * row) + segment;
            const std::uint32_t bottom = top + row;
            mesh.indices.insert(mesh.indices.end(), {top, top + 1, bottom});
            mesh.indices.insert(mesh.indices.end(), {top + 1, bottom + 1, bottom});
        }
    }
    return mesh;
}

/// 原点を囲む球面の上の一様な乱数の点
glm::vec3 randomDirection(std::mt19937& random)
{
    std::normal_distribution<float> normal(0.0F, 1.0F);
    return glm::normalize(glm::vec3(normal(random), normal(random), normal(random)));
}

/// 外から原点の近くへ向かう乱数のレイ
Ray randomRay(std::mt19937& random)
{
    constexpr float kStartRadius = 3.0F;
    constexpr float kTargetSpread = 0.5F;
    const glm::vec3 origin = randomDirection(random) * kStartRadius;
    const glm::vec3 target = randomDirection(random) * kTargetSpread;
    return Ray{.origin = origin, .direction = glm::normalize(target - origin)};
}

/// 立方体のマテリアル name の番号
std::uint32_t materialNamed(const Model& model, const std::string& name)
{
    for (std::uint32_t index = 0; index < model.materials.size(); ++index) {
        if (model.materials.at(index).name == name) {
            return index;
        }
    }
    return UINT32_MAX;
}

} // namespace

TEST(MeshBvhTest, HitsOneTriangle)
{
    const Mesh mesh = oneTriangle();
    const MeshBvh bvh(mesh);
    EXPECT_EQ(bvh.triangleCount(), 1U);
    const auto hit = bvh.raycast(Ray{.origin = {kQuarter, kQuarter, 1.0F}, .direction = kDown});
    ASSERT_TRUE(hit.has_value());
    EXPECT_EQ(hit.value_or(RayHit{}).triangle, 0U);
    EXPECT_NEAR(hit.value_or(RayHit{}).distance, 1.0F, kTolerance);
    EXPECT_NEAR(hit.value_or(RayHit{}).position.x, kQuarter, kTolerance);
    EXPECT_NEAR(hit.value_or(RayHit{}).barycentric.x, kQuarter, kTolerance);
    EXPECT_NEAR(hit.value_or(RayHit{}).barycentric.y, kQuarter, kTolerance);
    EXPECT_TRUE(hit.value_or(RayHit{}).frontFace);
}

TEST(MeshBvhTest, DescribeHitInterpolatesUvAndNormal)
{
    const Mesh mesh = oneTriangle();
    const auto hit = MeshBvh(mesh).raycast(
        Ray{.origin = {kQuarter, kQuarter, 1.0F}, .direction = kDown});
    ASSERT_TRUE(hit.has_value());
    const SurfacePoint point = describeHit(mesh, hit.value_or(RayHit{}));
    ASSERT_TRUE(point.uv.has_value());
    EXPECT_NEAR(point.uv.value_or(glm::vec2(-1.0F)).x, kQuarter, kTolerance);
    EXPECT_NEAR(point.uv.value_or(glm::vec2(-1.0F)).y, kQuarter, kTolerance);
    EXPECT_NEAR(glm::dot(point.normal, kUp), 1.0F, kTolerance);
    EXPECT_EQ(point.materialIndex, 0U);
}

TEST(MeshBvhTest, NoUvsMeansNoUv)
{
    Mesh mesh = oneTriangle();
    mesh.uvs.clear();
    const auto hit = MeshBvh(mesh).raycast(
        Ray{.origin = {kQuarter, kQuarter, 1.0F}, .direction = kDown});
    ASSERT_TRUE(hit.has_value());
    EXPECT_FALSE(describeHit(mesh, hit.value_or(RayHit{})).uv.has_value());
}

TEST(MeshBvhTest, Misses)
{
    const MeshBvh bvh(oneTriangle());
    // 三角形の外（斜辺の向こう）
    EXPECT_FALSE(bvh.raycast(Ray{.origin = {1.0F, 1.0F, 1.0F}, .direction = kDown}).has_value());
    // 反対の向き
    EXPECT_FALSE(
        bvh.raycast(Ray{.origin = {kQuarter, kQuarter, 1.0F}, .direction = kUp}).has_value());
    // 空の BVH
    EXPECT_FALSE(MeshBvh().raycast(Ray{}).has_value());
}

TEST(MeshBvhTest, BackFaces)
{
    const MeshBvh bvh(oneTriangle());
    const Ray from_below{.origin = {kQuarter, kQuarter, -1.0F}, .direction = kUp};
    const auto hit = bvh.raycast(from_below);
    ASSERT_TRUE(hit.has_value());
    EXPECT_FALSE(hit.value_or(RayHit{}).frontFace);
    EXPECT_FALSE(bvh.raycast(from_below, RaycastOptions{.cullBackFaces = true}).has_value());
}

TEST(MeshBvhTest, CubeNearestFaceAndMaterial)
{
    const Model cube = makeCubeModel();
    const MeshBvh bvh(cube.mesh);
    constexpr float kStart = 5.0F;
    constexpr float kFaceDistance = 4.5F; // +Z の面は z = 0.5
    const Ray ray{.origin = {0.1F, 0.2F, kStart}, .direction = kDown};
    const auto hit = bvh.raycast(ray);
    ASSERT_TRUE(hit.has_value());
    EXPECT_NEAR(hit.value_or(RayHit{}).distance, kFaceDistance, kTolerance);
    EXPECT_TRUE(hit.value_or(RayHit{}).frontFace);
    const SurfacePoint point = describeHit(cube.mesh, hit.value_or(RayHit{}));
    EXPECT_EQ(point.materialIndex, materialNamed(cube, "+Z"));
    EXPECT_NEAR(glm::dot(point.normal, kUp), 1.0F, kTolerance);
    // 手前の面より近くで打ち切る
    EXPECT_FALSE(bvh.raycast(ray, RaycastOptions{.maxDistance = 4.0F}).has_value());
}

TEST(MeshBvhTest, MatchesBruteForce)
{
    // 少し大きなメッシュで、BVH と全部を調べた結果が同じになる
    constexpr SphereDivisions kDivisions{.rings = 24, .segments = 32};
    constexpr int kRays = 500;
    const Mesh mesh = uvSphere(kDivisions);
    const MeshBvh bvh(mesh);
    const std::vector<MeshBvh> singles = singleTriangleBvhs(mesh);
    EXPECT_GT(bvh.nodeCount(), 1U);
    // NOLINTNEXTLINE(bugprone-random-generator-seed): 毎回同じ乱数で、結果を再現できるようにする
    std::mt19937 random(1);
    int hits = 0;
    for (int index = 0; index < kRays; ++index) {
        const Ray ray = randomRay(random);
        const std::optional<float> expected = bruteForce(singles, ray);
        const auto hit = bvh.raycast(ray);
        ASSERT_EQ(hit.has_value(), expected.has_value()) << "ray " << index;
        if (hit) {
            EXPECT_NEAR(hit.value_or(RayHit{}).distance, expected.value_or(0.0F), kTolerance);
            ++hits;
        }
    }
    EXPECT_GT(hits, 0);
}

TEST(MeshBvhTest, Measure100kTriangles)
{
    // 10 万ポリゴンの球で、作る時間とレイキャストの時間を計る（ADR-041 に記録する）。
    // 速さは PC と Debug / Release で大きく違うので、合否には使わない
    constexpr SphereDivisions kDivisions{.rings = 224, .segments = 224};
    constexpr int kRays = 10000;
    const Mesh mesh = uvSphere(kDivisions);
    ASSERT_GE(mesh.triangleCount(), 100000U);

    using Clock = std::chrono::steady_clock;
    const auto build_start = Clock::now();
    const MeshBvh bvh(mesh);
    const auto build_end = Clock::now();

    // NOLINTNEXTLINE(bugprone-random-generator-seed): 毎回同じ乱数で、結果を再現できるようにする
    std::mt19937 random(2);
    int hits = 0;
    const auto cast_start = Clock::now();
    for (int index = 0; index < kRays; ++index) {
        hits += bvh.raycast(randomRay(random)).has_value() ? 1 : 0;
    }
    const auto cast_end = Clock::now();

    using Milliseconds = std::chrono::duration<double, std::milli>;
    using Microseconds = std::chrono::duration<double, std::micro>;
    const double build_ms = Milliseconds(build_end - build_start).count();
    const double cast_us = Microseconds(cast_end - cast_start).count() / kRays;
    std::cout << "[ BVH      ] " << mesh.triangleCount() << " triangles, " << bvh.nodeCount()
              << " nodes, build " << build_ms << " ms, raycast " << cast_us << " us/ray, " << hits
              << " / " << kRays << " hits\n";
    RecordProperty("triangles", std::to_string(mesh.triangleCount()));
    RecordProperty("build_ms", std::to_string(build_ms));
    RecordProperty("raycast_us", std::to_string(cast_us));
    // 原点の近く（球の中）へ向かうレイは、すべて球に当たる
    EXPECT_EQ(hits, kRays);
}

TEST(ViewportRayTest, CenterLooksAtTarget)
{
    const Camera camera;
    constexpr glm::vec2 kSize{800.0F, 600.0F};
    const Ray ray = viewportRay(camera, kSize * 0.5F, kSize);
    EXPECT_EQ(ray.origin, camera.position);
    const glm::vec3 forward = glm::normalize(camera.target - camera.position);
    EXPECT_NEAR(glm::dot(ray.direction, forward), 1.0F, kTolerance);
}

TEST(ViewportRayTest, PointsOnTheRayProjectToThePixel)
{
    constexpr glm::vec3 kPosition{2.0F, 3.0F, 4.0F};
    constexpr glm::vec3 kTarget{0.0F, 0.5F, 0.0F};
    constexpr glm::vec2 kSize{640.0F, 480.0F};
    constexpr float kAlongRay = 3.0F;
    constexpr float kPixelTolerance = 1e-2F;
    Camera camera;
    camera.position = kPosition;
    camera.target = kTarget;
    const glm::mat4 view_projection = viewProjectionMatrix(camera, kSize.x / kSize.y);
    // 左上・右上・左下・右下の近く
    for (const glm::vec2 pixel :
         {glm::vec2(10, 20), glm::vec2(630, 15), glm::vec2(5, 470), glm::vec2(600, 400)}) {
        const Ray ray = viewportRay(camera, pixel, kSize);
        const glm::vec3 point = ray.origin + (ray.direction * kAlongRay);
        const glm::vec4 clip = view_projection * glm::vec4(point, 1.0F);
        const glm::vec2 ndc = glm::vec2(clip) / clip.w;
        const glm::vec2 projected = ((ndc + 1.0F) * 0.5F) * kSize;
        EXPECT_NEAR(projected.x, pixel.x, kPixelTolerance);
        EXPECT_NEAR(projected.y, pixel.y, kPixelTolerance);
    }
}
