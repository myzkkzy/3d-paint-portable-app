// 組み込みの形（立方体 #34、球 #106）。GPU を使わない
//   背面カリング（表は反時計回り）で正しく見えるには、どの三角形も外から見て反時計回りであること

#include "core/Primitives.h"
#include "core/Mesh.h"

#include <gtest/gtest.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <glm/vector_relational.hpp>

#include <algorithm>
#include <cstddef>
#include <set>
#include <tuple>

namespace {

using ppa3d::core::Model;

constexpr std::size_t kFaceCount = 6;
constexpr std::size_t kVerticesPerFace = 4;
constexpr std::size_t kIndicesPerFace = 6;
constexpr float kHalfSize = 0.5F;
constexpr float kTolerance = 1e-6F;

} // namespace

TEST(PrimitivesTest, CubeIsValidModelOfSixFaces)
{
    const Model cube = ppa3d::core::makeCubeModel();
    EXPECT_TRUE(ppa3d::core::isValid(cube));
    EXPECT_EQ(cube.mesh.vertexCount(), kFaceCount * kVerticesPerFace);
    EXPECT_EQ(cube.mesh.indices.size(), kFaceCount * kIndicesPerFace);
    EXPECT_EQ(cube.mesh.submeshes.size(), kFaceCount);
    EXPECT_EQ(cube.materials.size(), kFaceCount);
    EXPECT_TRUE(cube.mesh.hasUvs());
    // 頂点は一辺 1 の立方体の角にある
    EXPECT_TRUE(std::ranges::all_of(cube.mesh.positions, [](const glm::vec3& position) {
        return glm::all(glm::equal(glm::abs(position), glm::vec3(kHalfSize)));
    }));
}

TEST(PrimitivesTest, CubeTrianglesAreCounterClockwiseFromOutside)
{
    const ppa3d::core::Mesh mesh = ppa3d::core::makeCubeModel().mesh;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const glm::vec3 first = mesh.positions.at(mesh.indices.at(i));
        const glm::vec3 second = mesh.positions.at(mesh.indices.at(i + 1));
        const glm::vec3 third = mesh.positions.at(mesh.indices.at(i + 2));
        // 反時計回りなら、(second − first) × (third − first) は外向き（重心から離れる向き）になる
        const glm::vec3 normal = glm::cross(second - first, third - first);
        const glm::vec3 centroid = (first + second + third) / 3.0F;
        EXPECT_GT(glm::dot(normal, centroid), 0.0F) << "triangle " << i / 3;
    }
}

TEST(PrimitivesTest, CubeNormalsPointOutOfEachFace)
{
    const ppa3d::core::Mesh mesh = ppa3d::core::makeCubeModel().mesh;
    for (std::size_t i = 0; i < mesh.vertexCount(); ++i) {
        const glm::vec3& normal = mesh.normals.at(i);
        EXPECT_NEAR(glm::length(normal), 1.0F, kTolerance);
        // 法線の向きの座標は ±0.5（その面の上にある）
        EXPECT_NEAR(glm::dot(mesh.positions.at(i), normal), kHalfSize, kTolerance)
            << "vertex " << i;
    }
}

TEST(PrimitivesTest, CubeFacesHaveDistinctColors)
{
    const Model cube = ppa3d::core::makeCubeModel();
    std::set<std::tuple<float, float, float>> colors;
    for (const ppa3d::core::Material& material : cube.materials) {
        colors.emplace(material.baseColor.r, material.baseColor.g, material.baseColor.b);
        EXPECT_FLOAT_EQ(material.baseColor.a, 1.0F);
    }
    EXPECT_EQ(colors.size(), kFaceCount);
}

TEST(PrimitivesTest, SphereIsValidModelWithOutwardCounterClockwiseTriangles)
{
    // PBR のテストに使う球（#106）。頂点は半径 0.5 の上、法線は外向き、三角形は外から見て反時計回り
    const Model sphere = ppa3d::core::makeSphereModel();
    EXPECT_TRUE(ppa3d::core::isValid(sphere));
    ASSERT_EQ(sphere.materials.size(), 1U);
    ASSERT_EQ(sphere.mesh.submeshes.size(), 1U);
    EXPECT_EQ(sphere.mesh.submeshes.front().indexCount, sphere.mesh.indices.size());
    EXPECT_TRUE(sphere.mesh.hasUvs());
    // 極の段は 1 段に三角形 1 つずつ、ほかの段は 2 つずつ
    constexpr std::size_t kTriangles = static_cast<std::size_t>(ppa3d::core::kSphereSegments)
                                       * ((2 * ppa3d::core::kSphereRings) - 2);
    EXPECT_EQ(sphere.mesh.indices.size(), kTriangles * 3);
    constexpr float kRadius = 0.5F;
    for (std::size_t i = 0; i < sphere.mesh.vertexCount(); ++i) {
        const glm::vec3& position = sphere.mesh.positions.at(i);
        EXPECT_NEAR(glm::length(position), kRadius, kTolerance);
        EXPECT_NEAR(glm::length(sphere.mesh.normals.at(i)), 1.0F, kTolerance);
        EXPECT_GT(glm::dot(sphere.mesh.normals.at(i), position), 0.0F);
    }
    for (std::size_t i = 0; i < sphere.mesh.indices.size(); i += 3) {
        const glm::vec3& first = sphere.mesh.positions.at(sphere.mesh.indices.at(i));
        const glm::vec3& second = sphere.mesh.positions.at(sphere.mesh.indices.at(i + 1));
        const glm::vec3& third = sphere.mesh.positions.at(sphere.mesh.indices.at(i + 2));
        const glm::vec3 face_normal = glm::cross(second - first, third - first);
        // 面積があり、外を向いている
        EXPECT_GT(glm::dot(face_normal, first + second + third), 0.0F) << "triangle " << (i / 3);
    }
}
