// 新規作成の解像度とテクスチャセットの決め方（#76、ADR-038）

#include "core/NewDocument.h"

#include "core/Mesh.h"
#include "core/UvCheck.h"

#include <gtest/gtest.h>

#include <glm/vec4.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace {

using ppa3d::core::kDefaultTextureResolution;
using ppa3d::core::kTextureResolutions;
using ppa3d::core::Material;
using ppa3d::core::Model;
using ppa3d::core::NewDocumentPlan;
using ppa3d::core::parseTextureResolution;
using ppa3d::core::planNewDocument;
using ppa3d::core::Submesh;
using ppa3d::core::textureBytes;
using ppa3d::core::TextureResolution;
using ppa3d::core::textureSize;
using ppa3d::core::toString;
using ppa3d::core::UvReport;

/// 塗れるモデルの UV の検査の結果
UvReport paintableReport()
{
    return UvReport{.hasUvs = true, .triangleCount = 3};
}

/// 三角形 3 つ・マテリアル 3 つのモデル。区分のマテリアルは materials の番号で指定する
Model threeTriangles(std::uint32_t first, std::uint32_t second, std::uint32_t third)
{
    Model model;
    model.mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    model.mesh.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
    model.mesh.uvs = {{0, 0}, {1, 0}, {0, 1}};
    model.mesh.indices = {0, 1, 2, 0, 1, 2, 0, 1, 2};
    model.mesh.submeshes = {{.firstIndex = 0, .indexCount = 3, .materialIndex = first},
                            {.firstIndex = 3, .indexCount = 3, .materialIndex = second},
                            {.firstIndex = 6, .indexCount = 3, .materialIndex = third}};
    model.materials = {Material{.name = "Red", .baseColor = {1, 0, 0, 1}},
                       Material{.name = "Green", .baseColor = {0, 1, 0, 1}},
                       Material{.name = "Blue", .baseColor = {0, 0, 1, 0.5F}}};
    return model;
}

} // namespace

TEST(NewDocumentTest, DefaultIs2K)
{
    EXPECT_EQ(kDefaultTextureResolution, TextureResolution::Size2K);
    EXPECT_EQ(textureSize(kDefaultTextureResolution), 2048U);
}

TEST(NewDocumentTest, SizesArePowersOfTwoFrom256To8K)
{
    EXPECT_EQ(textureSize(TextureResolution::Size256), 256U);
    EXPECT_EQ(textureSize(TextureResolution::Size512), 512U);
    EXPECT_EQ(textureSize(TextureResolution::Size1K), 1024U);
    EXPECT_EQ(textureSize(TextureResolution::Size4K), 4096U);
    EXPECT_EQ(textureSize(TextureResolution::Size8K), 8192U);
    // 小さい順に並び、Undo のタイル（128 × 128。ADR-010）で割り切れる
    std::uint32_t previous = 0;
    for (const TextureResolution resolution : kTextureResolutions) {
        EXPECT_GT(textureSize(resolution), previous);
        EXPECT_EQ(textureSize(resolution) % 128U, 0U);
        previous = textureSize(resolution);
    }
}

TEST(NewDocumentTest, NamesRoundTrip)
{
    for (const TextureResolution resolution : kTextureResolutions) {
        EXPECT_EQ(parseTextureResolution(toString(resolution)), resolution)
            << std::string(toString(resolution));
    }
    EXPECT_EQ(toString(TextureResolution::Size2K), "2K");
    EXPECT_EQ(toString(TextureResolution::Size512), "512");
}

TEST(NewDocumentTest, ParsesLowerCaseSizesAndSpaces)
{
    EXPECT_EQ(parseTextureResolution("4k"), TextureResolution::Size4K);
    EXPECT_EQ(parseTextureResolution(" 1K "), TextureResolution::Size1K);
    EXPECT_EQ(parseTextureResolution("2048"), TextureResolution::Size2K);
    EXPECT_EQ(parseTextureResolution("256"), TextureResolution::Size256);
    EXPECT_EQ(parseTextureResolution("8192"), TextureResolution::Size8K);
}

TEST(NewDocumentTest, RejectsUnknownText)
{
    EXPECT_EQ(parseTextureResolution(""), std::nullopt);
    EXPECT_EQ(parseTextureResolution("3K"), std::nullopt);
    EXPECT_EQ(parseTextureResolution("1000"), std::nullopt);
    EXPECT_EQ(parseTextureResolution("128"), std::nullopt);
    EXPECT_EQ(parseTextureResolution("16K"), std::nullopt);
    EXPECT_EQ(parseTextureResolution("2048px"), std::nullopt);
    EXPECT_EQ(parseTextureResolution("-2048"), std::nullopt);
}

TEST(NewDocumentTest, TextureBytes)
{
    constexpr std::uint32_t kRgba8 = 4;
    // 2K の RGBA8 は 16MiB、4K は 64MiB
    EXPECT_EQ(textureBytes(TextureResolution::Size2K, kRgba8, false), 16ULL * 1024 * 1024);
    EXPECT_EQ(textureBytes(TextureResolution::Size4K, kRgba8, false), 64ULL * 1024 * 1024);
    // ミップマップ込み：256 × 256 から 1 × 1 までの合計（4 / 3 倍に近い）
    std::uint64_t expected = 0;
    for (std::uint64_t size = 256; size >= 1; size /= 2) {
        expected += size * size;
    }
    EXPECT_EQ(textureBytes(TextureResolution::Size256, 1, true), expected);
    // 8K の RGBA8 は 32 ビットに収まらない大きさにもなりうるので、64 ビットで数える
    EXPECT_EQ(textureBytes(TextureResolution::Size8K, kRgba8, false), 256ULL * 1024 * 1024);
}

TEST(NewDocumentTest, OneTextureSetPerUsedMaterial)
{
    // マテリアル 0 と 2 が使われ、1 は使われない。0 は離れた 2 つの区分にある（ADR-036）
    const Model model = threeTriangles(2, 0, 0);
    const std::optional<NewDocumentPlan> plan = planNewDocument(model,
                                                                paintableReport(),
                                                                TextureResolution::Size1K);
    ASSERT_TRUE(plan.has_value());
    EXPECT_EQ(plan->resolution, TextureResolution::Size1K);
    ASSERT_EQ(plan->textureSets.size(), 2U);
    // マテリアルの番号の順
    EXPECT_EQ(plan->textureSets.at(0).materialIndex, 0U);
    EXPECT_EQ(plan->textureSets.at(0).name, "Red");
    EXPECT_EQ(plan->textureSets.at(0).initialBaseColor, glm::vec4(1, 0, 0, 1));
    EXPECT_EQ(plan->textureSets.at(1).materialIndex, 2U);
    EXPECT_EQ(plan->textureSets.at(1).name, "Blue");
    EXPECT_EQ(plan->textureSets.at(1).initialBaseColor, glm::vec4(0, 0, 1, 0.5F));
}

TEST(NewDocumentTest, AllMaterialsUsed)
{
    const Model model = threeTriangles(0, 1, 2);
    const auto plan = planNewDocument(model, paintableReport(), kDefaultTextureResolution);
    ASSERT_TRUE(plan.has_value());
    ASSERT_EQ(plan->textureSets.size(), 3U);
    for (std::uint32_t index = 0; index < 3; ++index) {
        EXPECT_EQ(plan->textureSets.at(index).materialIndex, index);
    }
}

TEST(NewDocumentTest, EmptySubmeshIsIgnored)
{
    Model model = threeTriangles(0, 0, 0);
    model.mesh.submeshes.push_back({.firstIndex = 9, .indexCount = 0, .materialIndex = 1});
    const auto plan = planNewDocument(model, paintableReport(), kDefaultTextureResolution);
    ASSERT_TRUE(plan.has_value());
    ASSERT_EQ(plan->textureSets.size(), 1U);
    EXPECT_EQ(plan->textureSets.front().materialIndex, 0U);
}

TEST(NewDocumentTest, NoSubmeshesMeansMaterialZero)
{
    Model model = threeTriangles(0, 1, 2);
    model.mesh.submeshes.clear();
    const auto plan = planNewDocument(model, paintableReport(), kDefaultTextureResolution);
    ASSERT_TRUE(plan.has_value());
    ASSERT_EQ(plan->textureSets.size(), 1U);
    EXPECT_EQ(plan->textureSets.front().materialIndex, 0U);
    EXPECT_EQ(plan->textureSets.front().name, "Red");
}

TEST(NewDocumentTest, NoDocumentWhenNotPaintable)
{
    const Model model = threeTriangles(0, 1, 2);
    // UV が無い
    EXPECT_FALSE(planNewDocument(model, UvReport{}, kDefaultTextureResolution).has_value());
    // すべての三角形の UV がつぶれている
    const UvReport collapsed{.hasUvs = true, .triangleCount = 3, .collapsedTriangles = 3};
    EXPECT_FALSE(planNewDocument(model, collapsed, kDefaultTextureResolution).has_value());
}
