// ストロークで変わりうるタイル（#89、ADR-053）

#include "core/StrokeTiles.h"

#include "core/Brush.h"
#include "core/Mesh.h"

#include <gtest/gtest.h>

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <vector>

namespace {

using ppa3d::core::BrushStamp;
using ppa3d::core::Mesh;
using ppa3d::core::ScreenCoverage;
using ppa3d::core::strokeTiles;
using ppa3d::core::Submesh;
using ppa3d::core::tileRect;
using ppa3d::core::TileRect;
using ppa3d::core::tilesPerSide;

constexpr std::uint32_t kTextureSize = 512;
/// 512 の 1 辺のタイルの数（128 ずつ）
constexpr std::uint32_t kTilesPerSide = 4;
/// 画面の大きさ（物理ピクセル）
constexpr glm::uvec2 kScreen{200, 100};
/// 画面全体と、左半分（NDC）
constexpr glm::vec2 kScreenMin{-1.0F, -1.0F};
constexpr glm::vec2 kScreenMax{1.0F, 1.0F};
constexpr glm::vec2 kLeftHalfMax{0.0F, 1.0F};
/// 左上のタイル（0 番）の中に収まる UV
constexpr glm::vec2 kFirstTileUvMin{0.05F, 0.05F};
constexpr glm::vec2 kFirstTileUvMax{0.2F, 0.2F};

/// clip = 位置（w = 1）にする行列。位置の xy がそのまま NDC になる
glm::mat4 identity()
{
    return {1.0F};
}

/// 画面の NDC の四角 [ndcMin, ndcMax] を覆い、UV が [uvMin, uvMax] の四角形
struct Quad
{
    glm::vec2 ndcMin{0.0F};
    glm::vec2 ndcMax{0.0F};
    glm::vec2 uvMin{0.0F};
    glm::vec2 uvMax{0.0F};
    std::uint32_t material = 0;
};

/// quad を三角形 2 つにして足す
void addQuad(Mesh& mesh, const Quad& quad)
{
    const auto first = static_cast<std::uint32_t>(mesh.positions.size());
    const auto first_index = static_cast<std::uint32_t>(mesh.indices.size());
    const std::vector<glm::vec2> corners{{0.0F, 0.0F}, {1.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 1.0F}};
    for (const glm::vec2& corner : corners) {
        const glm::vec2 ndc = quad.ndcMin + ((quad.ndcMax - quad.ndcMin) * corner);
        mesh.positions.emplace_back(ndc, 0.0F);
        mesh.normals.emplace_back(0.0F, 0.0F, 1.0F);
        mesh.uvs.push_back(quad.uvMin + ((quad.uvMax - quad.uvMin) * corner));
    }
    for (const std::uint32_t index : {0U, 1U, 2U, 0U, 2U, 3U}) {
        mesh.indices.push_back(first + index);
    }
    mesh.submeshes.push_back(
        Submesh{.firstIndex = first_index,
                .indexCount = static_cast<std::uint32_t>(mesh.indices.size()) - first_index,
                .materialIndex = quad.material});
}

/// 画面の center（物理ピクセル）に半径 radius のスタンプを 1 つ当てた範囲
ScreenCoverage stampAt(glm::vec2 center, float radius = 4.0F)
{
    ScreenCoverage coverage(kScreen);
    const std::vector<BrushStamp> stamps{BrushStamp{.center = center, .radius = radius}};
    coverage.add(stamps);
    return coverage;
}

/// 画面の左半分に、UV の左上のタイル（0 番）の中に収まる四角形
Mesh leftHalfMesh()
{
    Mesh mesh;
    addQuad(mesh,
            Quad{.ndcMin = kScreenMin,
                 .ndcMax = kLeftHalfMax,
                 .uvMin = kFirstTileUvMin,
                 .uvMax = kFirstTileUvMax});
    return mesh;
}
TEST(StrokeTilesTest, TileGrid)
{
    EXPECT_EQ(tilesPerSide(kTextureSize), kTilesPerSide);
    EXPECT_EQ(tilesPerSide(200, 128), 2U); // 端の半端なタイルも数える
    EXPECT_EQ(tilesPerSide(0), 0U);
    EXPECT_EQ(tileRect(0, kTextureSize), (TileRect{.x = 0, .y = 0, .width = 128, .height = 128}));
    EXPECT_EQ(tileRect(5, kTextureSize),
              (TileRect{.x = 128, .y = 128, .width = 128, .height = 128}));
    EXPECT_EQ(tileRect(3, 200, 128), (TileRect{.x = 128, .y = 128, .width = 72, .height = 72}));
    EXPECT_EQ(tileRect(kTilesPerSide * kTilesPerSide, kTextureSize), TileRect{}); // 範囲外
}

TEST(StrokeTilesTest, CoverageMarksCellsUnderStamps)
{
    const ScreenCoverage coverage = stampAt({40.0F, 20.0F}, 4.0F);
    EXPECT_FALSE(coverage.empty());
    EXPECT_EQ(coverage.cells(), glm::uvec2(13, 7)); // 200 / 16 と 100 / 16 の切り上げ
    EXPECT_TRUE(coverage.marked({2, 1}));
    EXPECT_FALSE(coverage.marked({0, 0}));
    EXPECT_FALSE(coverage.marked({100, 100}));

    ScreenCoverage outside(kScreen);
    const std::vector<BrushStamp> stamps{BrushStamp{.center = {-50.0F, 20.0F}, .radius = 4.0F}};
    outside.add(stamps);
    EXPECT_TRUE(outside.empty());
}

TEST(StrokeTilesTest, NothingWithoutStamps)
{
    const Mesh mesh = leftHalfMesh();
    EXPECT_TRUE(strokeTiles(mesh, 0, identity(), ScreenCoverage(kScreen), kTextureSize).empty());
}

TEST(StrokeTilesTest, TilesOfTrianglesUnderTheStroke)
{
    const Mesh mesh = leftHalfMesh();
    // 左半分（四角形の上）を塗ると、その UV のタイル
    EXPECT_EQ(strokeTiles(mesh, 0, identity(), stampAt({50.0F, 50.0F}), kTextureSize),
              std::vector<std::uint32_t>{0});
    // 右半分（何も無い所）を塗っても、どのタイルも変わらない
    EXPECT_TRUE(strokeTiles(mesh, 0, identity(), stampAt({160.0F, 50.0F}), kTextureSize).empty());
}

TEST(StrokeTilesTest, UvBoundsSpanSeveralTiles)
{
    Mesh mesh;
    // UV の 0.3〜0.6（テクセル 153.6〜307.2）は、横も縦もタイル 1 と 2 に掛かる
    constexpr glm::vec2 kUvMin{0.3F, 0.3F};
    constexpr glm::vec2 kUvMax{0.6F, 0.6F};
    addQuad(mesh,
            Quad{.ndcMin = kScreenMin, .ndcMax = kScreenMax, .uvMin = kUvMin, .uvMax = kUvMax});
    const std::vector<std::uint32_t> expected{5, 6, 9, 10};
    EXPECT_EQ(strokeTiles(mesh, 0, identity(), stampAt({100.0F, 50.0F}), kTextureSize), expected);
}

TEST(StrokeTilesTest, OnlyTheGivenMaterial)
{
    Mesh mesh = leftHalfMesh();
    // 同じ所に重なる、別のマテリアルの四角形（UV は右下のタイル）
    constexpr glm::vec2 kUvMin{0.8F, 0.8F};
    constexpr glm::vec2 kUvMax{0.95F, 0.95F};
    addQuad(mesh,
            Quad{.ndcMin = kScreenMin,
                 .ndcMax = kLeftHalfMax,
                 .uvMin = kUvMin,
                 .uvMax = kUvMax,
                 .material = 1});
    EXPECT_EQ(strokeTiles(mesh, 0, identity(), stampAt({50.0F, 50.0F}), kTextureSize),
              std::vector<std::uint32_t>{0});
    EXPECT_EQ(strokeTiles(mesh, 1, identity(), stampAt({50.0F, 50.0F}), kTextureSize),
              std::vector<std::uint32_t>{15});
}

TEST(StrokeTilesTest, UvOutsideTheTextureIsSkipped)
{
    Mesh mesh;
    // UV が 1 より外の四角形は、塗る処理でもテクスチャの外になる
    constexpr glm::vec2 kUvMin{1.5F, 1.5F};
    constexpr glm::vec2 kUvMax{1.8F, 1.8F};
    addQuad(mesh,
            Quad{.ndcMin = kScreenMin, .ndcMax = kScreenMax, .uvMin = kUvMin, .uvMax = kUvMax});
    EXPECT_TRUE(strokeTiles(mesh, 0, identity(), stampAt({100.0F, 50.0F}), kTextureSize).empty());
}

TEST(StrokeTilesTest, TrianglesBehindTheCameraAreKept)
{
    Mesh mesh = leftHalfMesh();
    // w = −z にする行列で、z > 0 の頂点はカメラの後ろになる。どこに映るか分からないので含める
    glm::mat4 behind(1.0F);
    behind[2][3] = -1.0F; // clip.w = −z
    behind[3][3] = 0.0F;
    for (glm::vec3& position : mesh.positions) {
        position.z = 1.0F;
    }
    EXPECT_EQ(strokeTiles(mesh, 0, behind, stampAt({160.0F, 50.0F}), kTextureSize),
              std::vector<std::uint32_t>{0});
}

TEST(StrokeTilesTest, NoUvsNoTiles)
{
    Mesh mesh = leftHalfMesh();
    mesh.uvs.clear();
    EXPECT_TRUE(strokeTiles(mesh, 0, identity(), stampAt({50.0F, 50.0F}), kTextureSize).empty());
}

} // namespace
