// UV の検査（#73、ADR-035）
//   UV の形を手で決め、答え（重なりの割合・三角形の数）が計算で分かるモデルで確かめる。
//   格子を 64 × 64 にすると、マスの境目が 1/64 の倍数になり、割合がちょうど分かる

#include "core/UvCheck.h"
#include "core/Mesh.h"

#include <gtest/gtest.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

using ppa3d::core::checkUvs;
using ppa3d::core::Mesh;
using ppa3d::core::Submesh;
using ppa3d::core::UvCheckOptions;
using ppa3d::core::UvReport;

namespace {

constexpr int kResolution = 64;
constexpr UvCheckOptions kOptions{.maxResolution = kResolution};

constexpr glm::vec3 kUp{0.0F, 0.0F, 1.0F};

/// UV の矩形（左上と右下）
struct UvRect
{
    glm::vec2 min;
    glm::vec2 max;
};

/// 0.5（UV の 1 枚の半分）
constexpr float kHalf = 0.5F;
constexpr float kQuarter = 0.25F;
constexpr float kThreeQuarters = 0.75F;

UvRect rect(glm::vec2 min, glm::vec2 max)
{
    return {.min = min, .max = max};
}

/// 四角形を 1 つ足す（頂点はほかの四角形と共有しない）。diagonal_up なら、対角線を左下から右上に引く
void addQuad(Mesh& mesh, const UvRect& rect, bool diagonal_up = true)
{
    const auto base = static_cast<std::uint32_t>(mesh.positions.size());
    const std::array<glm::vec2, 4> corners{glm::vec2{rect.min.x, rect.max.y},
                                           glm::vec2{rect.max.x, rect.max.y},
                                           glm::vec2{rect.max.x, rect.min.y},
                                           glm::vec2{rect.min.x, rect.min.y}};
    for (const glm::vec2& corner : corners) {
        mesh.positions.emplace_back(corner, 0.0F);
        mesh.normals.push_back(kUp);
        mesh.uvs.push_back(corner);
    }
    if (diagonal_up) {
        mesh.indices.insert(mesh.indices.end(),
                            {base, base + 1, base + 2, base, base + 2, base + 3});
    } else {
        mesh.indices.insert(mesh.indices.end(),
                            {base, base + 1, base + 3, base + 1, base + 2, base + 3});
    }
}

/// 三角形を 1 つ足す
void addTriangle(Mesh& mesh, glm::vec2 first, glm::vec2 second, glm::vec2 third)
{
    const auto base = static_cast<std::uint32_t>(mesh.positions.size());
    for (const glm::vec2& tex_coord : {first, second, third}) {
        mesh.positions.emplace_back(tex_coord, 0.0F);
        mesh.normals.push_back(kUp);
        mesh.uvs.push_back(tex_coord);
    }
    mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2});
}

void finish(Mesh& mesh)
{
    mesh.submeshes = {Submesh{.firstIndex = 0,
                              .indexCount = static_cast<std::uint32_t>(mesh.indices.size()),
                              .materialIndex = 0}};
}

/// 四角形 1 つ（インデックス 6 つ）ごとに Submesh を作り、materials の順にマテリアルの番号を付ける
void finishWithMaterials(Mesh& mesh, std::initializer_list<std::uint32_t> materials)
{
    constexpr std::uint32_t kQuadIndices = 6;
    std::uint32_t first = 0;
    for (const std::uint32_t material : materials) {
        mesh.submeshes.push_back(
            Submesh{.firstIndex = first, .indexCount = kQuadIndices, .materialIndex = material});
        first += kQuadIndices;
    }
}

Mesh quads(std::initializer_list<UvRect> rects)
{
    Mesh mesh;
    for (const UvRect& rect : rects) {
        addQuad(mesh, rect);
    }
    finish(mesh);
    return mesh;
}

void expectNoOverlap(const UvReport& report)
{
    EXPECT_TRUE(report.isPaintable());
    EXPECT_FALSE(report.hasOverlap());
    EXPECT_EQ(report.overlappingTriangles, 0U);
    EXPECT_DOUBLE_EQ(report.overlapRatio, 0.0);
}

} // namespace

TEST(UvCheckTest, ReportsMissingUvs)
{
    Mesh mesh;
    mesh.positions = {{0.0F, 0.0F, 0.0F}, {1.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}};
    mesh.normals.assign(3, kUp);
    mesh.indices = {0, 1, 2};
    finish(mesh);

    const UvReport report = checkUvs(mesh, kOptions);

    EXPECT_FALSE(report.hasUvs);
    EXPECT_FALSE(report.isPaintable());
    EXPECT_EQ(report.triangleCount, 1U);
    EXPECT_EQ(report.resolution, 0);
}

TEST(UvCheckTest, AcceptsQuadCoveringWholeTile)
{
    const UvReport report = checkUvs(quads({rect({0.0F, 0.0F}, {1.0F, 1.0F})}), kOptions);

    expectNoOverlap(report);
    EXPECT_DOUBLE_EQ(report.coverage, 1.0);
    EXPECT_EQ(report.triangleCount, 2U);
    EXPECT_EQ(report.collapsedTriangles, 0U);
    EXPECT_EQ(report.resolution, kResolution);
}

// 1/32 の格子の四角形。対角線は列ごとに向きを変える。
// 64 × 64 のマスの中心が、四角形の辺の上には乗らず、対角線の上にちょうど乗る（左上の規則で一方だけが使う）。
// 重なりも隙間もなく、すべてのマスをちょうど 1 回ずつ使う
TEST(UvCheckTest, DoesNotCountSharedEdgesAsOverlap)
{
    constexpr int kCells = 32;
    Mesh mesh;
    for (int row = 0; row < kCells; ++row) {
        for (int column = 0; column < kCells; ++column) {
            const glm::vec2 min{static_cast<float>(column) / kCells,
                                static_cast<float>(row) / kCells};
            const glm::vec2 max{static_cast<float>(column + 1) / kCells,
                                static_cast<float>(row + 1) / kCells};
            addQuad(mesh, rect(min, max), (column % 2) == 0);
        }
    }
    finish(mesh);

    const UvReport report = checkUvs(mesh, kOptions);

    expectNoOverlap(report);
    EXPECT_DOUBLE_EQ(report.coverage, 1.0);
}

// 4 つの四角形が接する辺と頂点が、マスの中心にちょうど乗る（頂点は 6 つの三角形が共有する）。
// 辺の上のマスも含めて、すべてのマスをちょうど 1 回ずつ使う
TEST(UvCheckTest, DoesNotCountSharedVerticesOnSamplesAsOverlap)
{
    constexpr float kLow = 0.0F;
    constexpr float kMid = 32.5F / kResolution;
    constexpr float kHigh = 1.0F;
    const Mesh mesh = quads({rect({kLow, kLow}, {kMid, kMid}),
                             rect({kMid, kLow}, {kHigh, kMid}),
                             rect({kLow, kMid}, {kMid, kHigh}),
                             rect({kMid, kMid}, {kHigh, kHigh})});

    const UvReport report = checkUvs(mesh, kOptions);

    expectNoOverlap(report);
    EXPECT_DOUBLE_EQ(report.coverage, 1.0);
}

TEST(UvCheckTest, ReportsStackedQuadsAsFullOverlap)
{
    const UvRect half = rect({0.0F, 0.0F}, {kHalf, 1.0F});

    const UvReport report = checkUvs(quads({half, half}), kOptions);

    EXPECT_TRUE(report.hasOverlap());
    EXPECT_EQ(report.overlappingTriangles, 4U);
    EXPECT_DOUBLE_EQ(report.overlapRatio, 1.0);
}

// 0〜0.5 と 0.25〜0.75 の帯：使うマスは 0〜0.75、重なるのは 0.25〜0.5 → 1/3
TEST(UvCheckTest, MeasuresPartialOverlap)
{
    const UvReport report = checkUvs(quads({rect({0.0F, 0.0F}, {kHalf, 1.0F}),
                                            rect({kQuarter, 0.0F}, {kThreeQuarters, 1.0F})}),
                                     kOptions);

    EXPECT_EQ(report.overlappingTriangles, 4U);
    EXPECT_DOUBLE_EQ(report.coverage, 0.75);
    EXPECT_DOUBLE_EQ(report.overlapRatio, 1.0 / 3.0);
}

// 左右対称のモデルで、右半分の UV を左半分に鏡映して重ねたもの（UV の向きが逆の三角形も数える）
TEST(UvCheckTest, ReportsMirroredHalvesAsOverlap)
{
    Mesh mesh;
    addQuad(mesh, rect({0.0F, 0.0F}, {kHalf, 1.0F}));
    addQuad(mesh, rect({0.0F, 0.0F}, {kHalf, 1.0F}));
    for (std::size_t vertex = 4; vertex < mesh.uvs.size(); ++vertex) {
        mesh.uvs.at(vertex).x = kHalf - mesh.uvs.at(vertex).x; // 右半分は U が逆向き
        mesh.positions.at(vertex).x += 1.0F;
    }
    finish(mesh);

    const UvReport report = checkUvs(mesh, kOptions);

    EXPECT_EQ(report.overlappingTriangles, 4U);
    EXPECT_DOUBLE_EQ(report.overlapRatio, 1.0);
}

// 0〜1 の外の UV は、繰り返しで 1 枚に折り返す。1 枚ぶんずれているだけなら重ならない
TEST(UvCheckTest, WrapsShiftedUvsIntoOneTile)
{
    const UvReport report = checkUvs(quads({rect({1.0F, 0.0F}, {1.0F + kHalf, 1.0F}),
                                            rect({-kHalf, -3.0F}, {0.0F, -2.0F})}),
                                     kOptions);

    expectNoOverlap(report);
    EXPECT_DOUBLE_EQ(report.coverage, 1.0); // 左半分と右半分に折り返す
}

// 2 枚ぶん繰り返す UV は、自分自身と重なる
TEST(UvCheckTest, ReportsRepeatingUvsAsOverlap)
{
    const UvReport report = checkUvs(quads({rect({0.0F, 0.0F}, {2.0F, 1.0F})}), kOptions);

    EXPECT_EQ(report.overlappingTriangles, 2U);
    EXPECT_DOUBLE_EQ(report.overlapRatio, 1.0);
}

// UV が 1 点につぶれた三角形は、塗れない三角形として数える（重なりには数えない）
TEST(UvCheckTest, CountsCollapsedTriangles)
{
    Mesh mesh;
    constexpr glm::vec2 kLineStart{0.2F, 0.2F};
    constexpr glm::vec2 kLineMiddle{0.4F, 0.4F};
    constexpr glm::vec2 kLineEnd{0.6F, 0.6F};
    addQuad(mesh, rect({0.0F, 0.0F}, {1.0F, 1.0F}));
    addTriangle(mesh, {0.0F, 0.0F}, {0.0F, 0.0F}, {0.0F, 0.0F});
    addTriangle(mesh, kLineStart, kLineMiddle, kLineEnd); // 線
    finish(mesh);

    const UvReport report = checkUvs(mesh, kOptions);

    EXPECT_TRUE(report.isPaintable());
    EXPECT_EQ(report.triangleCount, 4U);
    EXPECT_EQ(report.collapsedTriangles, 2U);
    EXPECT_FALSE(report.hasOverlap());
}

TEST(UvCheckTest, IsNotPaintableWhenEveryTriangleIsCollapsed)
{
    Mesh mesh;
    addTriangle(mesh, {kHalf, kHalf}, {kHalf, kHalf}, {kHalf, kHalf});
    addTriangle(mesh, {0.0F, 0.0F}, {0.0F, 0.0F}, {0.0F, 0.0F});
    finish(mesh);

    const UvReport report = checkUvs(mesh, kOptions);

    EXPECT_TRUE(report.hasUvs);
    EXPECT_FALSE(report.isPaintable());
    EXPECT_EQ(report.collapsedTriangles, 2U);
}

// 広く繰り返す UV（床のタイルなど）は、調べるマスの数が予算に収まるよう格子を粗くする
TEST(UvCheckTest, LowersResolutionForWideUvs)
{
    constexpr UvCheckOptions kSmallBudget{.maxResolution = 1024, .sampleBudget = 1.0e5};

    const UvReport report = checkUvs(quads({rect({0.0F, 0.0F}, {10.0F, 10.0F})}), kSmallBudget);

    EXPECT_LT(report.resolution, kSmallBudget.maxResolution);
    EXPECT_GE(report.resolution, 16);
    EXPECT_EQ(report.overlappingTriangles, 2U);
    EXPECT_DOUBLE_EQ(report.overlapRatio, 1.0);
}

// UV がとても広い三角形は、塗らずに重なりとして数える（時間がかからない）
TEST(UvCheckTest, CountsHugeUvTrianglesAsOverlapWithoutFilling)
{
    Mesh mesh;
    constexpr float kHugeUv = 1.0e6F;
    addQuad(mesh, rect({0.0F, 0.0F}, {kHalf, kHalf}));
    addTriangle(mesh, {0.0F, 0.0F}, {kHugeUv, 0.0F}, {0.0F, kHugeUv});
    finish(mesh);

    const UvReport report = checkUvs(mesh, kOptions);

    EXPECT_EQ(report.overlappingTriangles, 1U);
    EXPECT_DOUBLE_EQ(report.coverage, 0.25); // 広い三角形はマスを使わない
    EXPECT_DOUBLE_EQ(report.overlapRatio, 0.0);
}

// マテリアルごとに別のテクスチャを持つので（F-18）、マテリアルの違う三角形どうしは重なりに数えない（ADR-036）
TEST(UvCheckTest, DoesNotCountOverlapAcrossMaterials)
{
    Mesh mesh;
    addQuad(mesh, rect({0.0F, 0.0F}, {1.0F, 1.0F}));
    addQuad(mesh, rect({0.0F, 0.0F}, {1.0F, 1.0F}));
    finishWithMaterials(mesh, {0, 1});

    const UvReport report = checkUvs(mesh, kOptions);

    expectNoOverlap(report);
    EXPECT_DOUBLE_EQ(report.coverage, 1.0); // どちらのマテリアルも 1 枚を全部使う
}

// 同じマテリアルなら、離れた区分どうしでも重なりに数える。
// マテリアル 0 は同じ所を 2 回使い（重なる）、マテリアル 1 は 1 回だけ使う（重ならない）
TEST(UvCheckTest, CountsOverlapWithinSameMaterialAcrossSubmeshes)
{
    Mesh mesh;
    for (int quad = 0; quad < 3; ++quad) {
        addQuad(mesh, rect({0.0F, 0.0F}, {1.0F, 1.0F}));
    }
    finishWithMaterials(mesh, {0, 1, 0});

    const UvReport report = checkUvs(mesh, kOptions);

    EXPECT_EQ(report.overlappingTriangles, 4U); // マテリアル 0 の 4 つだけ
    EXPECT_DOUBLE_EQ(report.coverage, 1.0);
    EXPECT_DOUBLE_EQ(report.overlapRatio, 0.5); // 使うマスの半分（マテリアル 0 の分）が重なる
}
