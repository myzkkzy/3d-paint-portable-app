// タンジェントの計算（#72、ADR-034）
//   MikkTSpace の計算そのものはライブラリ（原作のコード）に任せる。ここでは渡し方を確かめる：
//   UV の原点（左上）と w の符号、UV の回転・鏡映、鏡映の継ぎ目での頂点の分け方、曲面での向き

#include "core/Tangents.h"
#include "core/Mesh.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

using ppa3d::core::computeTangents;
using ppa3d::core::Material;
using ppa3d::core::Mesh;
using ppa3d::core::Model;
using ppa3d::core::Submesh;

namespace {

constexpr float kTolerance = 1e-4F;

constexpr glm::vec3 kUp{0.0F, 0.0F, 1.0F};

/// 1 つの Submesh で indices の全体を覆う
void coverWithOneSubmesh(Mesh& mesh)
{
    mesh.submeshes = {Submesh{.firstIndex = 0,
                              .indexCount = static_cast<std::uint32_t>(mesh.indices.size()),
                              .materialIndex = 0}};
}

/// z = 0 の平面にある 1 × 1 の四角形（+z を向く）。uvs は左下・右下・右上・左上の順
Mesh quad(const std::array<glm::vec2, 4>& uvs)
{
    Mesh mesh;
    mesh.positions = {{0.0F, 0.0F, 0.0F},
                      {1.0F, 0.0F, 0.0F},
                      {1.0F, 1.0F, 0.0F},
                      {0.0F, 1.0F, 0.0F}};
    mesh.normals.assign(mesh.positions.size(), kUp);
    mesh.uvs.assign(uvs.begin(), uvs.end());
    mesh.indices = {0, 1, 2, 0, 2, 3};
    coverWithOneSubmesh(mesh);
    return mesh;
}

/// 2 つの四角形が x = 1 の辺を共有し、UV は辺で左右対称（左は U = x、右は U = 2 - x）。
/// 辺の頂点は UV も同じなので、1 つの頂点を左右で共有している
constexpr std::array<glm::vec3, 6> kSeamPositions{glm::vec3{0.0F, 0.0F, 0.0F},
                                                  glm::vec3{1.0F, 0.0F, 0.0F},
                                                  glm::vec3{2.0F, 0.0F, 0.0F},
                                                  glm::vec3{0.0F, 1.0F, 0.0F},
                                                  glm::vec3{1.0F, 1.0F, 0.0F},
                                                  glm::vec3{2.0F, 1.0F, 0.0F}};
constexpr std::array<glm::vec2, 6> kSeamUvs{glm::vec2{0.0F, 1.0F},
                                            glm::vec2{1.0F, 1.0F},
                                            glm::vec2{0.0F, 1.0F},
                                            glm::vec2{0.0F, 0.0F},
                                            glm::vec2{1.0F, 0.0F},
                                            glm::vec2{0.0F, 0.0F}};
/// 前半の 6 つが左の四角形、後半の 6 つが右の四角形
constexpr std::array<std::uint32_t, 12> kSeamIndices{0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4};
/// 辺の上の頂点の x と U
constexpr float kSeamX = 1.0F;

Mesh mirroredSeam()
{
    Mesh mesh;
    mesh.positions.assign(kSeamPositions.begin(), kSeamPositions.end());
    mesh.normals.assign(mesh.positions.size(), kUp);
    mesh.uvs.assign(kSeamUvs.begin(), kSeamUvs.end());
    mesh.indices.assign(kSeamIndices.begin(), kSeamIndices.end());
    coverWithOneSubmesh(mesh);
    return mesh;
}

/// UV 球の分割数
constexpr int kRings = 16;
constexpr int kSegments = 32;

std::uint32_t sphereVertex(int ring, int segment)
{
    return static_cast<std::uint32_t>((ring * (kSegments + 1)) + segment);
}

/// 経度 segment の東向き（U が増える向き）
glm::vec3 eastAt(int segment)
{
    const double phi = 2.0 * std::numbers::pi * segment / kSegments;
    return {static_cast<float>(std::cos(phi)), 0.0F, static_cast<float>(-std::sin(phi))};
}

/// 半径 1 の UV 球。U は経度（東向きに増える）、V は緯度（北極が 0、左上原点）。
/// 四角形の対角線を列ごとに交互にして、どの経線についても鏡に映した形にする。
/// そうすると各頂点のタンジェントは、まわりの三角形の重みの付け方によらず、ちょうど東を向く
Mesh uvSphere()
{
    Mesh mesh;
    for (int ring = 0; ring <= kRings; ++ring) {
        const double theta = std::numbers::pi * ring / kRings;
        for (int segment = 0; segment <= kSegments; ++segment) {
            const double phi = 2.0 * std::numbers::pi * segment / kSegments;
            const glm::vec3 point(static_cast<float>(std::sin(theta) * std::sin(phi)),
                                  static_cast<float>(std::cos(theta)),
                                  static_cast<float>(std::sin(theta) * std::cos(phi)));
            mesh.positions.push_back(point);
            mesh.normals.push_back(point);
            mesh.uvs.emplace_back(static_cast<float>(segment) / kSegments,
                                  static_cast<float>(ring) / kRings);
        }
    }
    for (int ring = 0; ring < kRings; ++ring) {
        for (int segment = 0; segment < kSegments; ++segment) {
            const std::uint32_t top_left = sphereVertex(ring, segment);
            const std::uint32_t bottom_left = sphereVertex(ring + 1, segment);
            const std::uint32_t bottom_right = sphereVertex(ring + 1, segment + 1);
            const std::uint32_t top_right = sphereVertex(ring, segment + 1);
            if (segment % 2 == 0) {
                mesh.indices.insert(mesh.indices.end(),
                                    {top_left,
                                     bottom_left,
                                     bottom_right,
                                     top_left,
                                     bottom_right,
                                     top_right});
            } else {
                mesh.indices.insert(mesh.indices.end(),
                                    {top_left,
                                     bottom_left,
                                     top_right,
                                     bottom_left,
                                     bottom_right,
                                     top_right});
            }
        }
    }
    coverWithOneSubmesh(mesh);
    return mesh;
}

/// bitangent（w × cross(normal, tangent)）
glm::vec3 bitangentOf(const Mesh& mesh, std::size_t vertex)
{
    const glm::vec4& tangent = mesh.tangents.at(vertex);
    return tangent.w * glm::cross(mesh.normals.at(vertex), glm::vec3(tangent));
}

bool near(const glm::vec3& first, const glm::vec3& second)
{
    return glm::length(first - second) < kTolerance;
}

/// vertex のタンジェントが tangent の向きで、w が sign、bitangent が bitangent の向きか
bool hasFrame(const Mesh& mesh,
              std::size_t vertex,
              const glm::vec3& tangent,
              float sign,
              const glm::vec3& bitangent)
{
    return near(glm::vec3(mesh.tangents.at(vertex)), tangent) && mesh.tangents.at(vertex).w == sign
           && near(bitangentOf(mesh, vertex), bitangent);
}

/// すべての頂点が同じ向き（tangent・w・bitangent）か
bool allVerticesHaveFrame(const Mesh& mesh,
                          const glm::vec3& tangent,
                          float sign,
                          const glm::vec3& bitangent)
{
    for (std::size_t vertex = 0; vertex < mesh.vertexCount(); ++vertex) {
        if (!hasFrame(mesh, vertex, tangent, sign, bitangent)) {
            return false;
        }
    }
    return true;
}

bool isValidMesh(const Mesh& mesh)
{
    return ppa3d::core::isValid(
        Model{.mesh = mesh, .materials = {Material{}}, .images = {}, .skippedTextures = {}});
}

/// 長さ 1・法線に直交・w が ±1 か
void expectOrthonormal(const Mesh& mesh)
{
    ASSERT_EQ(mesh.tangents.size(), mesh.positions.size());
    for (std::size_t vertex = 0; vertex < mesh.tangents.size(); ++vertex) {
        const glm::vec4& tangent = mesh.tangents.at(vertex);
        EXPECT_NEAR(glm::length(glm::vec3(tangent)), 1.0F, kTolerance) << vertex;
        EXPECT_NEAR(glm::dot(glm::vec3(tangent), mesh.normals.at(vertex)), 0.0F, kTolerance)
            << vertex;
        EXPECT_EQ(std::abs(tangent.w), 1.0F) << vertex;
    }
}

} // namespace

TEST(TangentsTest, PointsBitangentToTextureUp)
{
    // UV は左上原点：下の辺が v = 1、上の辺が v = 0。
    // tangent は U が増える向き（+x）、bitangent はテクスチャの上（+y）
    Mesh mesh = quad({glm::vec2{0.0F, 1.0F}, {1.0F, 1.0F}, {1.0F, 0.0F}, {0.0F, 0.0F}});
    ASSERT_TRUE(computeTangents(mesh));
    expectOrthonormal(mesh);
    EXPECT_EQ(mesh.vertexCount(), 4U);
    EXPECT_TRUE(allVerticesHaveFrame(mesh, {1.0F, 0.0F, 0.0F}, 1.0F, {0.0F, 1.0F, 0.0F}));
}

TEST(TangentsTest, FollowsRotatedUvs)
{
    // UV を 90 度回す：U は +y に、テクスチャの上は -x に向く
    Mesh mesh = quad({glm::vec2{0.0F, 0.0F}, {0.0F, 1.0F}, {1.0F, 1.0F}, {1.0F, 0.0F}});
    ASSERT_TRUE(computeTangents(mesh));
    expectOrthonormal(mesh);
    EXPECT_TRUE(allVerticesHaveFrame(mesh, {0.0F, 1.0F, 0.0F}, 1.0F, {-1.0F, 0.0F, 0.0F}));
}

TEST(TangentsTest, FlipsSignForMirroredUvs)
{
    // U を左右反転：tangent は -x になり、w を -1 にして bitangent はテクスチャの上（+y）のまま
    Mesh mesh = quad({glm::vec2{1.0F, 1.0F}, {0.0F, 1.0F}, {0.0F, 0.0F}, {1.0F, 0.0F}});
    ASSERT_TRUE(computeTangents(mesh));
    expectOrthonormal(mesh);
    EXPECT_TRUE(allVerticesHaveFrame(mesh, {-1.0F, 0.0F, 0.0F}, -1.0F, {0.0F, 1.0F, 0.0F}));
}

TEST(TangentsTest, SplitsVerticesOnMirroredUvSeam)
{
    // 辺の 2 頂点は、左右で w が違うので分ける
    Mesh mesh = mirroredSeam();
    ASSERT_TRUE(computeTangents(mesh));
    expectOrthonormal(mesh);
    EXPECT_TRUE(isValidMesh(mesh));
    EXPECT_EQ(mesh.vertexCount(), kSeamPositions.size() + 2);
    EXPECT_EQ(mesh.indices.size(), kSeamIndices.size());
    const glm::vec3 texture_up(0.0F, 1.0F, 0.0F);
    for (std::size_t corner = 0; corner < mesh.indices.size(); ++corner) {
        const bool left = corner < kSeamIndices.size() / 2;
        EXPECT_TRUE(hasFrame(mesh,
                             mesh.indices.at(corner),
                             {left ? 1.0F : -1.0F, 0.0F, 0.0F},
                             left ? 1.0F : -1.0F,
                             texture_up))
            << corner;
    }
    // 分けた頂点も、位置・法線・UV は元のまま（辺の上）
    for (std::size_t vertex = kSeamPositions.size(); vertex < mesh.vertexCount(); ++vertex) {
        EXPECT_EQ(mesh.positions.at(vertex).x, kSeamX) << vertex;
        EXPECT_EQ(mesh.uvs.at(vertex).x, kSeamX) << vertex;
        EXPECT_EQ(mesh.normals.at(vertex), kUp) << vertex;
    }
}

TEST(TangentsTest, MatchesEastAndNorthOnSphere)
{
    Mesh mesh = uvSphere();
    ASSERT_TRUE(computeTangents(mesh));
    expectOrthonormal(mesh);
    EXPECT_TRUE(isValidMesh(mesh));
    // 極と、UV の継ぎ目の列（片側にしか三角形が無い）を除く頂点で、tangent が東、bitangent が北を向く
    for (int ring = 1; ring < kRings; ++ring) {
        for (int segment = 1; segment < kSegments; ++segment) {
            const std::uint32_t vertex = sphereVertex(ring, segment);
            const glm::vec3 east = eastAt(segment);
            const glm::vec3 north = glm::cross(mesh.normals.at(vertex), east);
            EXPECT_TRUE(hasFrame(mesh, vertex, east, 1.0F, north)) << ring << ", " << segment;
        }
    }
}

TEST(TangentsTest, GivesPerpendicularTangentWhenUvsCollapse)
{
    // UV がすべて同じ点：向きが決まらないので、法線に直交する向きを入れる
    constexpr glm::vec2 kCenter{0.5F, 0.5F};
    Mesh mesh = quad({kCenter, kCenter, kCenter, kCenter});
    ASSERT_TRUE(computeTangents(mesh));
    expectOrthonormal(mesh);
    EXPECT_TRUE(isValidMesh(mesh));
}

TEST(TangentsTest, LeavesTangentsEmptyWithoutUvs)
{
    Mesh mesh = quad({});
    mesh.uvs.clear();
    mesh.tangents.assign(mesh.positions.size(), glm::vec4(1.0F)); // 前の結果が残っていても消す
    EXPECT_FALSE(computeTangents(mesh));
    EXPECT_FALSE(mesh.hasTangents());
    EXPECT_EQ(mesh.vertexCount(), 4U);
}

TEST(TangentsTest, MakesMeshInvalidWithWrongTangentCount)
{
    Mesh mesh = quad({glm::vec2{0.0F, 1.0F}, {1.0F, 1.0F}, {1.0F, 0.0F}, {0.0F, 0.0F}});
    mesh.tangents.assign(mesh.positions.size() - 1, glm::vec4(1.0F, 0.0F, 0.0F, 1.0F));
    EXPECT_FALSE(isValidMesh(mesh));
}
