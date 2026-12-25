// 新規作成の解像度とテクスチャセットの決め方（#76、ADR-038）

#include "core/NewDocument.h"

#include "core/Channel.h"
#include "core/Mesh.h"
#include "core/UvCheck.h"

#include <gtest/gtest.h>

#include <glm/vec4.hpp>

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using ppa3d::core::Channel;
using ppa3d::core::channelIndex;
using ppa3d::core::fitTextureResolution;
using ppa3d::core::kDefaultTextureResolution;
using ppa3d::core::kTextureResolutions;
using ppa3d::core::Material;
using ppa3d::core::MaterialTexture;
using ppa3d::core::Model;
using ppa3d::core::NewDocumentPlan;
using ppa3d::core::parseTextureResolution;
using ppa3d::core::planNewDocument;
using ppa3d::core::textureBytes;
using ppa3d::core::TextureResolution;
using ppa3d::core::textureSize;
using ppa3d::core::toString;
using ppa3d::core::UvReport;

/// 三角形 1 つのインデックスの数
constexpr std::uint32_t kTriangle = 3;
/// 半透明（アルファ）
constexpr float kHalf = 0.5F;
/// RGBA8 の 1 テクセルのバイト数
constexpr std::uint32_t kRgba8 = 4;
/// 1 MiB
constexpr std::uint64_t kMebibyte = std::uint64_t{1024} * 1024;
/// Undo のタイルの 1 辺（ADR-010）
constexpr std::uint32_t kUndoTile = 128;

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
    model.mesh.submeshes
        = {{.firstIndex = 0, .indexCount = kTriangle, .materialIndex = first},
           {.firstIndex = kTriangle, .indexCount = kTriangle, .materialIndex = second},
           {.firstIndex = 2 * kTriangle, .indexCount = kTriangle, .materialIndex = third}};
    model.materials = {Material{.name = "Red", .baseColor = {1, 0, 0, 1}},
                       Material{.name = "Green", .baseColor = {0, 1, 0, 1}},
                       Material{.name = "Blue", .baseColor = {0, 0, 1, kHalf}}};
    return model;
}

/// 塗れるモデルの計画を作る（作れなければ例外にしてテストを失敗させる）
NewDocumentPlan plan(const Model& model, TextureResolution resolution = kDefaultTextureResolution)
{
    std::optional<NewDocumentPlan> result = planNewDocument(model, paintableReport(), resolution);
    if (!result) {
        throw std::runtime_error("planNewDocument returned no plan");
    }
    return std::move(*result);
}

} // namespace

TEST(NewDocumentTest, DefaultIs2K)
{
    EXPECT_EQ(kDefaultTextureResolution, TextureResolution::Size2K);
    EXPECT_EQ(textureSize(kDefaultTextureResolution), 2048U);
}

TEST(NewDocumentTest, SizesFrom256To8K)
{
    EXPECT_EQ(textureSize(TextureResolution::Size256), 256U);
    EXPECT_EQ(textureSize(TextureResolution::Size512), 512U);
    EXPECT_EQ(textureSize(TextureResolution::Size1K), 1024U);
    EXPECT_EQ(textureSize(TextureResolution::Size4K), 4096U);
    EXPECT_EQ(textureSize(TextureResolution::Size8K), 8192U);
}

TEST(NewDocumentTest, SizesIncreaseAndFitUndoTiles)
{
    // 小さい順に並び、Undo のタイルで割り切れる
    std::uint32_t previous = 0;
    for (const TextureResolution resolution : kTextureResolutions) {
        const std::uint32_t size = textureSize(resolution);
        EXPECT_GT(size, previous);
        EXPECT_EQ(size % kUndoTile, 0U);
        previous = size;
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
    EXPECT_EQ(parseTextureResolution("02048"), std::nullopt);
}

TEST(NewDocumentTest, TextureBytes)
{
    // 2K の RGBA8 は 16MiB、4K は 64MiB、8K は 256MiB（64 ビットで数える）
    EXPECT_EQ(textureBytes(TextureResolution::Size2K, kRgba8, false), 16 * kMebibyte);
    EXPECT_EQ(textureBytes(TextureResolution::Size4K, kRgba8, false), 64 * kMebibyte);
    EXPECT_EQ(textureBytes(TextureResolution::Size8K, kRgba8, false), 256 * kMebibyte);
}

TEST(NewDocumentTest, TextureBytesWithMipmaps)
{
    // 256 × 256 から 1 × 1 までの合計（4 / 3 倍に近い）
    std::uint64_t expected = 0;
    for (std::uint64_t size = textureSize(TextureResolution::Size256); size >= 1; size /= 2) {
        expected += size * size;
    }
    EXPECT_EQ(textureBytes(TextureResolution::Size256, 1, true), expected);
}

TEST(NewDocumentTest, FitKeepsResolutionWithinTheGpuLimit)
{
    // Vulkan 1.3 が保証するのは 4096 まで。8K は 4K に下げる
    constexpr std::uint32_t kGuaranteed = 4096;
    EXPECT_EQ(fitTextureResolution(TextureResolution::Size8K, kGuaranteed),
              TextureResolution::Size4K);
    EXPECT_EQ(fitTextureResolution(TextureResolution::Size2K, kGuaranteed),
              TextureResolution::Size2K);
    // 上限が 2 のべき乗でなくても、収まる中で一番大きいものにする
    constexpr std::uint32_t kOddLimit = 3000;
    EXPECT_EQ(fitTextureResolution(TextureResolution::Size8K, kOddLimit), TextureResolution::Size2K);
    constexpr std::uint32_t kLarge = 16384;
    EXPECT_EQ(fitTextureResolution(TextureResolution::Size8K, kLarge), TextureResolution::Size8K);
}

TEST(NewDocumentTest, FitFallsBackToTheSmallest)
{
    EXPECT_EQ(fitTextureResolution(TextureResolution::Size1K, 0), TextureResolution::Size256);
}

TEST(NewDocumentTest, OneTextureSetPerUsedMaterial)
{
    // マテリアル 0 と 2 が使われ、1 は使われない。0 は離れた 2 つの区分にある（ADR-036）
    const NewDocumentPlan result = plan(threeTriangles(2, 0, 0), TextureResolution::Size1K);
    EXPECT_EQ(result.resolution, TextureResolution::Size1K);
    ASSERT_EQ(result.textureSets.size(), 2U);
    // マテリアルの番号の順
    EXPECT_EQ(result.textureSets.at(0).materialIndex, 0U);
    EXPECT_EQ(result.textureSets.at(0).name, "Red");
    EXPECT_EQ(result.textureSets.at(0).initialBaseColor, glm::vec4(1, 0, 0, 1));
    EXPECT_EQ(result.textureSets.at(1).materialIndex, 2U);
    EXPECT_EQ(result.textureSets.at(1).name, "Blue");
    EXPECT_EQ(result.textureSets.at(1).initialBaseColor, glm::vec4(0, 0, 1, kHalf));
}

TEST(NewDocumentTest, AllMaterialsUsed)
{
    const NewDocumentPlan result = plan(threeTriangles(0, 1, 2));
    EXPECT_EQ(result.resolution, kDefaultTextureResolution);
    ASSERT_EQ(result.textureSets.size(), 3U);
    for (std::uint32_t index = 0; index < 3; ++index) {
        EXPECT_EQ(result.textureSets.at(index).materialIndex, index);
    }
}

TEST(NewDocumentTest, EmptySubmeshIsIgnored)
{
    Model model = threeTriangles(0, 0, 0);
    model.mesh.submeshes.push_back(
        {.firstIndex = 3 * kTriangle, .indexCount = 0, .materialIndex = 1});
    const NewDocumentPlan result = plan(model);
    ASSERT_EQ(result.textureSets.size(), 1U);
    EXPECT_EQ(result.textureSets.front().materialIndex, 0U);
}

TEST(NewDocumentTest, NoSubmeshesMeansMaterialZero)
{
    Model model = threeTriangles(0, 1, 2);
    model.mesh.submeshes.clear();
    const NewDocumentPlan result = plan(model);
    ASSERT_EQ(result.textureSets.size(), 1U);
    EXPECT_EQ(result.textureSets.front().materialIndex, 0U);
    EXPECT_EQ(result.textureSets.front().name, "Red");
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

TEST(NewDocumentTest, TakesTheSurfaceAndTexturesOfTheMaterial)
{
    Model model = threeTriangles(0, 1, 1);
    model.images.push_back({.name = "color.png", .bytes = {}});
    Material& textured = model.materials.at(0);
    textured.roughness = kHalf;
    textured.metallic = 1.0F;
    textured.textures.at(channelIndex(Channel::Normal)) = MaterialTexture{};
    textured.textures.at(channelIndex(Channel::BaseColor)) = MaterialTexture{};
    const NewDocumentPlan result = plan(model);
    ASSERT_EQ(result.textureSets.size(), 2U);
    EXPECT_EQ(result.textureSets.at(0).initialRoughness, std::optional(kHalf));
    EXPECT_EQ(result.textureSets.at(0).initialMetallic, std::optional(1.0F));
    EXPECT_EQ(result.textureSets.at(0).importedChannels,
              (std::vector<Channel>{Channel::BaseColor, Channel::Normal}));
    // 値もテクスチャも無いマテリアル
    EXPECT_FALSE(result.textureSets.at(1).initialRoughness.has_value());
    EXPECT_FALSE(result.textureSets.at(1).initialMetallic.has_value());
    EXPECT_TRUE(result.textureSets.at(1).importedChannels.empty());
}
