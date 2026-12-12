// core::Mesh の確認と大きさ（#32）

#include "core/Mesh.h"

#include <gtest/gtest.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace {

using ppa3d::core::Bounds;
using ppa3d::core::computeBounds;
using ppa3d::core::computeUvBounds;
using ppa3d::core::isValid;
using ppa3d::core::Material;
using ppa3d::core::Model;

/// 三角形 2 つ（マテリアル 2 つ）の正しいモデル
Model twoTriangles()
{
    Model model;
    model.mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {2, -1, 3}};
    model.mesh.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    model.mesh.indices = {0, 1, 2, 1, 3, 2};
    model.mesh.submeshes = {{.firstIndex = 0, .indexCount = 3, .materialIndex = 0},
                            {.firstIndex = 3, .indexCount = 3, .materialIndex = 1}};
    model.materials = {Material{.name = "A"}, Material{.name = "B"}};
    return model;
}

} // namespace

TEST(MeshTest, ValidModelPasses)
{
    const Model model = twoTriangles();
    EXPECT_TRUE(isValid(model));
    EXPECT_EQ(model.mesh.vertexCount(), 4U);
    EXPECT_EQ(model.mesh.triangleCount(), 2U);
    EXPECT_FALSE(model.mesh.hasUvs());
}

TEST(MeshTest, DetectsBrokenModels)
{
    Model normals = twoTriangles();
    normals.mesh.normals.pop_back(); // 法線の数が違う
    EXPECT_FALSE(isValid(normals));

    Model uvs = twoTriangles();
    uvs.mesh.uvs = {{0, 0}}; // UV の数が違う
    EXPECT_FALSE(isValid(uvs));

    Model index = twoTriangles();
    index.mesh.indices.back() = 4; // 頂点の範囲外
    EXPECT_FALSE(isValid(index));

    Model gap = twoTriangles();
    gap.mesh.submeshes.pop_back(); // indices を覆いきっていない
    EXPECT_FALSE(isValid(gap));

    Model material = twoTriangles();
    material.mesh.submeshes.back().materialIndex = 2; // マテリアルの範囲外
    EXPECT_FALSE(isValid(material));

    Model no_material = twoTriangles();
    no_material.materials.clear();
    no_material.mesh.submeshes.clear();
    no_material.mesh.indices.clear();
    EXPECT_FALSE(isValid(no_material));
}

TEST(MeshTest, BoundsEncloseAllVertices)
{
    const Bounds bounds = computeBounds(twoTriangles().mesh);
    EXPECT_EQ(bounds.min, glm::vec3(0, -1, 0));
    EXPECT_EQ(bounds.max, glm::vec3(2, 1, 3));
    const Bounds empty = computeBounds(ppa3d::core::Mesh{});
    EXPECT_EQ(empty.min, glm::vec3(0));
    EXPECT_EQ(empty.max, glm::vec3(0));
}

TEST(MeshTest, UvBoundsEncloseAllUvs)
{
    constexpr float kLeft = -0.5F;
    constexpr float kRight = 1.5F;
    constexpr float kMiddle = 0.5F;
    Model model = twoTriangles();
    model.mesh.uvs = {{kMiddle, kMiddle}, {kRight, 0.0F}, {0.0F, 1.0F}, {kLeft, kMiddle}};
    const ppa3d::core::UvBounds bounds = computeUvBounds(model.mesh);
    EXPECT_EQ(bounds.min, glm::vec2(kLeft, 0.0F));
    EXPECT_EQ(bounds.max, glm::vec2(kRight, 1.0F));
    const ppa3d::core::UvBounds empty = computeUvBounds(twoTriangles().mesh); // UV が無い
    EXPECT_EQ(empty.min, glm::vec2(0.0F));
    EXPECT_EQ(empty.max, glm::vec2(0.0F));
}
