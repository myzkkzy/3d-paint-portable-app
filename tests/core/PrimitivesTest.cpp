// 組み込みの立方体（#34）。GPU を使わない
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
