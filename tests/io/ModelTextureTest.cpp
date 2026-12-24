// モデルに付いているテクスチャの読み込み（#110、F-19、ADR-076）。GPU を使わないので CI でも実行する
//   埋め込みの画像は assets/test/models/textured-quad.glb、ほかの場合はテストの中で小さな glTF・OBJ を書いて確かめる

#include "core/Channel.h"
#include "core/Image.h"
#include "core/Mesh.h"
#include "io/AssimpImporter.h"
#include "io/IImporter.h"
#include "io/ModelTextureReader.h"
#include "io/PngWriter.h"

#include <gtest/gtest.h>
#include <stb_image_write.h>

#include <glm/vec4.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

using ppa3d::core::Channel;
using ppa3d::core::MaterialTexture;
using ppa3d::core::Model;
using ppa3d::core::ModelImage;
using ppa3d::core::SkippedTexture;
using ppa3d::core::SkippedTextureReason;
using ppa3d::core::TextureImage;

using Bytes = std::vector<std::uint8_t>;
using Texel = std::vector<int>;

constexpr std::uint32_t kSize = 8;

Model load(const std::filesystem::path& path)
{
    ppa3d::io::AssimpImporter importer;
    ppa3d::io::ImportResult result = importer.importModel(path);
    if (!result.model) {
        throw std::runtime_error("failed to import: " + result.error.detail);
    }
    return std::move(*result.model);
}

/// 全体が 1 色の PNG
Bytes solidPng(const std::array<std::uint8_t, 4>& color,
               std::uint32_t width = 4,
               std::uint32_t height = 4)
{
    Bytes pixels;
    for (std::uint32_t i = 0; i < width * height; ++i) {
        pixels.insert(pixels.end(), color.begin(), color.end());
    }
    Bytes png;
    EXPECT_TRUE(ppa3d::io::encodePng(ppa3d::io::PngSource{.width = width,
                                                          .height = height,
                                                          .components = 4,
                                                          .pixels = pixels,
                                                          .srgb = false},
                                     png)
                    .ok());
    return png;
}

/// 全体が 1 色の JPEG
Bytes solidJpeg(const std::array<std::uint8_t, 3>& color)
{
    constexpr int kSide = 16;
    constexpr int kQuality = 95;
    Bytes pixels;
    for (int i = 0; i < kSide * kSide; ++i) {
        pixels.insert(pixels.end(), color.begin(), color.end());
    }
    Bytes jpeg;
    // 引数の並びは stb の決まり
    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
    const auto append = [](void* context, void* data, int size) {
        const std::span<const std::uint8_t> bytes(static_cast<const std::uint8_t*>(data),
                                                  static_cast<std::size_t>(size));
        auto* target = static_cast<Bytes*>(context);
        target->insert(target->end(), bytes.begin(), bytes.end());
    };
    EXPECT_NE(stbi_write_jpg_to_func(append, &jpeg, kSide, kSide, 3, pixels.data(), kQuality), 0);
    return jpeg;
}

/// source を channel の画像にする（読めなければ例外にしてテストを失敗させる）
TextureImage read(const Bytes& source,
                  Channel channel,
                  const glm::vec4& factor = glm::vec4(1.0F),
                  std::uint32_t size = kSize)
{
    TextureImage image;
    std::string detail;
    if (!ppa3d::io::readModelTexture(ModelImage{.name = "image", .bytes = source},
                                     channel,
                                     factor,
                                     size,
                                     image,
                                     detail)) {
        throw std::runtime_error("cannot read the texture: " + detail);
    }
    return image;
}

/// model の最初のマテリアルの channel のテクスチャを読む
TextureImage readChannel(const Model& model, Channel channel, std::uint32_t size)
{
    const std::optional<MaterialTexture>& texture = model.materials.at(0).textures.at(
        ppa3d::core::channelIndex(channel));
    if (!texture) {
        throw std::runtime_error("the material has no texture for the channel");
    }
    return read(model.images.at(texture->image).bytes, channel, texture->factor, size);
}

// 列と行の順は、画像の座標（x, y）と同じ
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
Texel texelAt(const TextureImage& image, std::uint32_t column, std::uint32_t row)
{
    const std::size_t bytes = ppa3d::core::bytesPerTexel(image.format);
    const std::size_t offset = ((std::size_t{row} * image.width) + column) * bytes;
    Texel texel;
    for (std::size_t i = 0; i < bytes; ++i) {
        texel.push_back(image.pixels.at(offset + i));
    }
    return texel;
}

bool hasTexture(const Model& model, Channel channel)
{
    return model.materials.at(0).textures.at(ppa3d::core::channelIndex(channel)).has_value();
}

/// テストごとのフォルダ（日本語を含む）に、モデルと画像を書く
class ModelTextureImportTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        const std::string name = ::testing::UnitTest::GetInstance()->current_test_info()->name();
        m_root = std::filesystem::temp_directory_path()
                 / (std::filesystem::path(u8"ppa3d-テクスチャ-") += name);
        std::error_code error;
        std::filesystem::remove_all(m_root, error);
        std::filesystem::create_directories(folder());
    }
    void TearDown() override
    {
        std::error_code error;
        std::filesystem::remove_all(m_root, error);
    }

    [[nodiscard]] std::filesystem::path folder() const { return m_root / "model"; }

    /// モデルのフォルダからの相対パスに書く
    void write(const std::filesystem::path& relative, const Bytes& bytes) const
    {
        const std::filesystem::path path = folder() / relative;
        std::filesystem::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::binary);
        for (const std::uint8_t byte : bytes) {
            file.put(static_cast<char>(byte));
        }
        ASSERT_TRUE(file.good());
    }
    void writeText(const std::filesystem::path& relative, std::string_view text) const
    {
        write(relative, Bytes(text.begin(), text.end()));
    }

    /// 三角形 1 つの glTF を書いて読む。material はマテリアルの中身、uri は 1 つだけある画像の場所
    [[nodiscard]] Model importGltf(std::string_view material, std::string_view uri) const
    {
        // 位置 3 つ（(0,0,0)、(1,0,0)、(0,1,0)）と UV 3 つ（(0,0)、(1,0)、(0,1)）の float
        const std::string zero(4, '\0');
        const std::string one("\0\0\x80\x3f", 4);
        const std::string positions = zero + zero + zero + one + zero + zero + zero + one + zero;
        const std::string uvs = zero + zero + one + zero + zero + one;
        writeText("mesh.bin", positions + uvs);
        writeText("model.gltf",
                  R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
"nodes":[{"mesh":0}],
"meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1,"TEXCOORD_1":1},"material":0}]}],
"buffers":[{"byteLength":60,"uri":"mesh.bin"}],
"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":24}],
"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},
{"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"}],
"extensionsUsed":["KHR_texture_transform"],
"images":[{"uri":")" + std::string(uri)
                      + R"("}],"textures":[{"source":0}],"materials":[{)" + std::string(material)
                      + "}]}");
        return load(folder() / "model.gltf");
    }

private:
    std::filesystem::path m_root;
};

constexpr std::string_view kBaseColorTexture
    = R"("pbrMetallicRoughness":{"baseColorTexture":{"index":0}})";

} // namespace

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers): 画素の値は、そのまま並べたほうが読みやすい

TEST(ModelTextureTest, ReadsTheTexturesEmbeddedInAGlb)
{
    const Model model = load(std::filesystem::path(PPA3D_TEST_ASSET_DIR) / "models"
                             / "textured-quad.glb");
    ASSERT_EQ(model.materials.size(), 1U);
    EXPECT_EQ(model.images.size(), 3U); // ラフネスとメタリックは同じ画像を使う
    EXPECT_TRUE(model.skippedTextures.empty());
    EXPECT_FALSE(hasTexture(model, Channel::Height));

    constexpr std::uint32_t kTextureSize = 256;
    constexpr std::uint32_t kLow = 40;
    constexpr std::uint32_t kHigh = 215;
    constexpr std::uint32_t kMiddle = 128;
    // 画像の上の行が、テクスチャの上の行になる
    const TextureImage color = readChannel(model, Channel::BaseColor, kTextureSize);
    EXPECT_EQ(color.format, ppa3d::core::ChannelFormat::Rgba8Srgb);
    EXPECT_EQ(texelAt(color, kLow, kLow), (Texel{255, 0, 0, 255}));
    EXPECT_EQ(texelAt(color, kHigh, kLow), (Texel{0, 255, 0, 255}));
    EXPECT_EQ(texelAt(color, kLow, kHigh), (Texel{0, 0, 255, 255}));
    EXPECT_EQ(texelAt(color, kHigh, kHigh), (Texel{255, 255, 255, 255}));

    // G がラフネス、B がメタリック
    const TextureImage roughness = readChannel(model, Channel::Roughness, kTextureSize);
    EXPECT_EQ(texelAt(roughness, kLow, kLow), (Texel{230, 255}));
    EXPECT_EQ(texelAt(roughness, kHigh, kLow), (Texel{77, 255}));
    const TextureImage metallic = readChannel(model, Channel::Metallic, kTextureSize);
    EXPECT_EQ(texelAt(metallic, kLow, kLow), (Texel{0, 255}));
    EXPECT_EQ(texelAt(metallic, kHigh, kLow), (Texel{255, 255}));

    const TextureImage normal = readChannel(model, Channel::Normal, kTextureSize);
    EXPECT_EQ(texelAt(normal, kLow, kLow), (Texel{128, 128, 255, 255})); // 平らな所はちょうど平ら
    EXPECT_EQ(texelAt(normal, kLow, kMiddle), (Texel{128, 218, 218, 255}));
}

TEST(ModelTextureTest, KeepsEveryColorWhenNothingChanges)
{
    // 大きさも係数も変えなければ、sRGB の値は 1 つも変わらない
    constexpr std::uint32_t kLevels = 256;
    Bytes pixels;
    for (std::uint32_t row = 0; row < kLevels; ++row) {
        for (std::uint32_t level = 0; level < kLevels; ++level) {
            const auto value = static_cast<std::uint8_t>(level);
            pixels.insert(pixels.end(), {value, value, value, UINT8_MAX});
        }
    }
    Bytes png;
    ASSERT_TRUE(ppa3d::io::encodePng(ppa3d::io::PngSource{.width = kLevels,
                                                          .height = kLevels,
                                                          .components = 4,
                                                          .pixels = pixels,
                                                          .srgb = false},
                                     png)
                    .ok());
    EXPECT_TRUE(read(png, Channel::BaseColor, glm::vec4(1.0F), kLevels).pixels == pixels);
}

TEST(ModelTextureTest, AppliesTheFactors)
{
    constexpr float kHalf = 0.5F;
    // ベースカラーの係数はリニアで掛ける：白 × 0.5（リニア）＝ sRGB の 188。A は使わない
    EXPECT_EQ(texelAt(read(solidPng({255, 255, 255, 10}),
                           Channel::BaseColor,
                           glm::vec4(kHalf, 1.0F, 0.0F, kHalf)),
                      0,
                      0),
              (Texel{188, 255, 0, 255}));
    EXPECT_EQ(texelAt(read(solidPng({0, 200, 100, 255}), Channel::Roughness, glm::vec4(kHalf)),
                      0,
                      0),
              (Texel{100, 255}));
    EXPECT_EQ(texelAt(read(solidPng({0, 200, 100, 255}), Channel::Metallic, glm::vec4(kHalf)), 0, 0),
              (Texel{50, 255}));
    // 法線の強さ 0 は平ら
    EXPECT_EQ(texelAt(read(solidPng({218, 128, 218, 255}), Channel::Normal, glm::vec4(0.0F)), 0, 0),
              (Texel{128, 128, 255, 255}));
}

TEST(ModelTextureTest, AveragesColorsInLinearSpace)
{
    // 白と黒を半分ずつ 1 画素に縮めると、リニアの 0.5（sRGB の 188）になる
    Bytes png;
    const Bytes pixels{0, 0, 0, 255, 255, 255, 255, 255};
    ASSERT_TRUE(ppa3d::io::encodePng(ppa3d::io::PngSource{.width = 2,
                                                          .height = 1,
                                                          .components = 4,
                                                          .pixels = pixels,
                                                          .srgb = false},
                                     png)
                    .ok());
    EXPECT_EQ(texelAt(read(png, Channel::BaseColor, glm::vec4(1.0F), 1), 0, 0),
              (Texel{188, 188, 188, 255}));
}

TEST(ModelTextureTest, StretchesAnImageThatIsNotSquare)
{
    const TextureImage image = read(solidPng({10, 20, 30, 255}, 3, 17), Channel::BaseColor);
    EXPECT_EQ(image.width, kSize);
    EXPECT_EQ(image.height, kSize);
    EXPECT_EQ(texelAt(image, kSize - 1, kSize - 1), (Texel{10, 20, 30, 255}));
}

TEST(ModelTextureTest, ReadsJpeg)
{
    const Bytes jpeg = solidJpeg({200, 100, 50});
    EXPECT_TRUE(ppa3d::io::canReadModelImage(jpeg));
    const Texel texel = texelAt(read(jpeg, Channel::BaseColor), 0, 0);
    constexpr int kJpegError = 4;
    EXPECT_NEAR(texel.at(0), 200, kJpegError);
    EXPECT_NEAR(texel.at(1), 100, kJpegError);
    EXPECT_NEAR(texel.at(2), 50, kJpegError);
}

TEST(ModelTextureTest, RejectsDamagedImages)
{
    EXPECT_FALSE(ppa3d::io::canReadModelImage({}));
    EXPECT_FALSE(ppa3d::io::canReadModelImage(Bytes{'R', 'I', 'F', 'F', 0, 0, 0, 0}));
    // 見出しは正しいが、途中で切れている
    Bytes png = solidPng({1, 2, 3, 255});
    png.resize(png.size() / 2);
    TextureImage image;
    std::string detail;
    EXPECT_FALSE(ppa3d::io::readModelTexture(ModelImage{.name = "broken.png", .bytes = png},
                                             Channel::BaseColor,
                                             glm::vec4(1.0F),
                                             kSize,
                                             image,
                                             detail));
    EXPECT_TRUE(detail.starts_with("broken.png")) << detail;
    EXPECT_TRUE(image.pixels.empty());
}

TEST_F(ModelTextureImportTest, ReadsExternalFilesAndFactors)
{
    write(std::filesystem::path(u8"画像") / "my color.png", solidPng({255, 255, 255, 255}));
    const Model model = importGltf(
        R"("pbrMetallicRoughness":{"baseColorFactor":[0.5,0.25,0,1],"metallicFactor":0.25,
"roughnessFactor":0.75,"baseColorTexture":{"index":0},"metallicRoughnessTexture":{"index":0}},
"normalTexture":{"index":0,"scale":0.5})",
        // 「画像/my color.png」を URI で書いたもの
        "%E7%94%BB%E5%83%8F/my%20color.png");
    EXPECT_TRUE(model.skippedTextures.empty());
    ASSERT_EQ(model.images.size(), 1U);
    EXPECT_EQ(model.images.at(0).name, "my%20color.png");
    const auto& material = model.materials.at(0);
    EXPECT_FLOAT_EQ(material.roughness.value_or(0.0F), 0.75F);
    EXPECT_FLOAT_EQ(material.metallic.value_or(0.0F), 0.25F);
    const auto factor = [&](Channel channel) {
        return material.textures.at(ppa3d::core::channelIndex(channel))
            .value_or(MaterialTexture{.image = 0, .factor = glm::vec4(-1.0F)})
            .factor;
    };
    EXPECT_EQ(factor(Channel::BaseColor), glm::vec4(0.5F, 0.25F, 0.0F, 1.0F));
    EXPECT_FLOAT_EQ(factor(Channel::Roughness).x, 0.75F);
    EXPECT_FLOAT_EQ(factor(Channel::Metallic).x, 0.25F);
    EXPECT_FLOAT_EQ(factor(Channel::Normal).x, 0.5F);
}

TEST_F(ModelTextureImportTest, UsesTheGltfDefaultsWithoutFactors)
{
    const Model model = importGltf(R"("name":"Plain")", "unused.png");
    EXPECT_EQ(model.materials.at(0).metallic, std::optional(1.0F));
    EXPECT_EQ(model.materials.at(0).roughness, std::optional(1.0F));
    EXPECT_TRUE(model.images.empty());
    EXPECT_TRUE(model.skippedTextures.empty()); // 使わない画像は、無くても知らせない
}

TEST_F(ModelTextureImportTest, ReportsMissingAndUnsupportedImages)
{
    const Model missing = importGltf(kBaseColorTexture, "textures/none.png");
    EXPECT_FALSE(hasTexture(missing, Channel::BaseColor));
    EXPECT_EQ(missing.skippedTextures,
              (std::vector<SkippedTexture>{
                  {.name = "none.png", .reason = SkippedTextureReason::NotFound}}));

    writeText("color.webp", "RIFF    WEBPVP8 ");
    const Model unsupported = importGltf(kBaseColorTexture, "color.webp");
    EXPECT_FALSE(hasTexture(unsupported, Channel::BaseColor));
    EXPECT_EQ(unsupported.skippedTextures,
              (std::vector<SkippedTexture>{
                  {.name = "color.webp", .reason = SkippedTextureReason::UnsupportedFormat}}));
}

TEST_F(ModelTextureImportTest, SkipsTexturesWithOtherUvs)
{
    write("color.png", solidPng({1, 2, 3, 255}));
    const std::vector<SkippedTexture> expected{
        {.name = "color.png", .reason = SkippedTextureReason::UnsupportedUv}};
    const Model second_uv
        = importGltf(R"("pbrMetallicRoughness":{"baseColorTexture":{"index":0,"texCoord":1}})",
                     "color.png");
    EXPECT_FALSE(hasTexture(second_uv, Channel::BaseColor));
    EXPECT_EQ(second_uv.skippedTextures, expected);

    const auto transformed = [&](const std::string& transform) {
        return importGltf(R"("pbrMetallicRoughness":{"baseColorTexture":{"index":0,"extensions":)"
                          R"({"KHR_texture_transform":)"
                              + transform + "}}}",
                          "color.png");
    };
    EXPECT_EQ(transformed(R"({"scale":[2,2]})").skippedTextures, expected);
    EXPECT_EQ(transformed(R"({"offset":[0.5,0]})").skippedTextures, expected);
    // 何も変えない変形なら、そのまま使える
    EXPECT_TRUE(hasTexture(transformed(R"({"offset":[0,0],"scale":[1,1]})"), Channel::BaseColor));
}

TEST_F(ModelTextureImportTest, DoesNotOpenAbsolutePaths)
{
    // モデルのフォルダの外にあるファイルを絶対パスで指しても、開かない
    write("../outside/color.png", solidPng({1, 2, 3, 255}));
    const std::u8string outside = (folder().parent_path() / "outside" / "color.png")
                                      .generic_u8string();
    const std::string absolute(outside.begin(), outside.end());
    EXPECT_EQ(importGltf(kBaseColorTexture, absolute).skippedTextures,
              (std::vector<SkippedTexture>{
                  {.name = "color.png", .reason = SkippedTextureReason::NotFound}}));
    // 相対パスなら、外でもよい
    EXPECT_TRUE(
        hasTexture(importGltf(kBaseColorTexture, "../outside/color.png"), Channel::BaseColor));
    // 絶対パスでも、モデルと同じフォルダに同じ名前のファイルがあれば、それを使う
    write("color.png", solidPng({4, 5, 6, 255}));
    const Model beside = importGltf(kBaseColorTexture, absolute);
    ASSERT_TRUE(hasTexture(beside, Channel::BaseColor));
    EXPECT_EQ(texelAt(readChannel(beside, Channel::BaseColor, kSize), 0, 0), (Texel{4, 5, 6, 255}));
}

TEST_F(ModelTextureImportTest, ReadsOnlyTheBaseColorOfAnObj)
{
    write("color.png", solidPng({255, 255, 255, 255}));
    write("bump.png", solidPng({128, 128, 255, 255}));
    writeText("model.mtl", "newmtl Paint\nKd 0.5 0.5 0.5\nmap_Kd color.png\nnorm bump.png\n");
    writeText("model.obj",
              "mtllib model.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0 1\n"
              "usemtl Paint\nf 1/1 2/2 3/3\n");
    const Model model = load(folder() / "model.obj");
    ASSERT_TRUE(hasTexture(model, Channel::BaseColor));
    EXPECT_EQ(texelAt(readChannel(model, Channel::BaseColor, kSize), 0, 0),
              (Texel{188, 188, 188, 255}));
    EXPECT_FALSE(hasTexture(model, Channel::Normal));
    EXPECT_FALSE(model.materials.at(0).roughness.has_value()); // 既定の値を使う
    EXPECT_FALSE(model.materials.at(0).metallic.has_value());
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
