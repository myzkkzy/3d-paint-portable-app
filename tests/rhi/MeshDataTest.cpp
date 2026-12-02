// 仮のメッシュ（色付きの立方体。#31）のデータ。GPU を使わない
//   背面カリング（表は反時計回り）で正しく見えるには、どの三角形も外から見て反時計回りであること

#include "rhi/vulkan/MeshRenderer.h"

#include <gtest/gtest.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <glm/vector_relational.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <tuple>

namespace {

using ppa3d::rhi::vk::coloredCube;
using ppa3d::rhi::vk::ColoredMesh;
using ppa3d::rhi::vk::ColoredVertex;

constexpr std::size_t kFaceCount = 6;
constexpr std::size_t kVerticesPerFace = 4;
constexpr std::size_t kIndicesPerFace = 6;
constexpr float kHalfSize = 0.5F;

} // namespace

TEST(MeshDataTest, CubeHasSixFacesOfTwoTriangles)
{
    const ColoredMesh cube = coloredCube();
    EXPECT_EQ(cube.vertices.size(), kFaceCount * kVerticesPerFace);
    EXPECT_EQ(cube.indices.size(), kFaceCount * kIndicesPerFace);
    EXPECT_TRUE(std::ranges::all_of(cube.indices, [&](std::uint16_t index) {
        return index < cube.vertices.size();
    }));
    // 頂点は一辺 1 の立方体の角にある
    EXPECT_TRUE(std::ranges::all_of(cube.vertices, [](const ColoredVertex& vertex) {
        return glm::all(glm::equal(glm::abs(vertex.position), glm::vec3(kHalfSize)));
    }));
}

TEST(MeshDataTest, CubeTrianglesAreCounterClockwiseFromOutside)
{
    const ColoredMesh cube = coloredCube();
    for (std::size_t i = 0; i + 2 < cube.indices.size(); i += 3) {
        const glm::vec3 first = cube.vertices.at(cube.indices.at(i)).position;
        const glm::vec3 second = cube.vertices.at(cube.indices.at(i + 1)).position;
        const glm::vec3 third = cube.vertices.at(cube.indices.at(i + 2)).position;
        // 反時計回りなら、(second − first) × (third − first) は外向き（重心から離れる向き）になる
        const glm::vec3 normal = glm::cross(second - first, third - first);
        const glm::vec3 centroid = (first + second + third) / 3.0F;
        EXPECT_GT(glm::dot(normal, centroid), 0.0F) << "triangle " << i / 3;
    }
}

TEST(MeshDataTest, CubeFacesHaveDistinctColors)
{
    const ColoredMesh cube = coloredCube();
    std::set<std::tuple<float, float, float>> colors;
    for (const ColoredVertex& vertex : cube.vertices) {
        colors.emplace(vertex.color.r, vertex.color.g, vertex.color.b);
    }
    EXPECT_EQ(colors.size(), kFaceCount);
}
