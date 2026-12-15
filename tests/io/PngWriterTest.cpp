// PNG の書き出し。8bit（#86、ADR-048）と 16bit（#112、ADR-068）

#include "io/PngWriter.h"
#include "core/Image.h"
#include "render/Image.h"

#include <gtest/gtest.h>
// 16bit の PNG を読み直すのに使う（実装は src/io/StbImage.c）
#include <stb_image.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

using ppa3d::core::ImageRgba8;
using ppa3d::io::encodePng16;
using ppa3d::io::ExportErrorCode;
using ppa3d::io::PngSource16;
using ppa3d::io::writePng;

constexpr std::uint32_t kWidth = 7;
constexpr std::uint32_t kHeight = 5;
constexpr std::size_t kChannels = 4;

/// 画素ごとに値が違う画像（A も 255 以外を含む。縦横の大きさも違う）
ImageRgba8 makeImage(std::uint8_t first = 0)
{
    ImageRgba8 image{.width = kWidth, .height = kHeight, .pixels = {}};
    image.pixels.resize(std::size_t{kWidth} * kHeight * kChannels);
    std::uint8_t value = first;
    for (std::uint8_t& byte : image.pixels) {
        byte = value++;
    }
    return image;
}

/// 16bit の値の並び。8bit に丸めると同じになる値も、上位と下位のバイトが違う値も含む
std::vector<std::uint16_t> makeValues16(std::size_t count)
{
    std::vector<std::uint16_t> values(count);
    constexpr std::uint32_t kStep = 4099; // 65536 と互いに素
    std::uint32_t value = 1;
    for (std::uint16_t& item : values) {
        item = static_cast<std::uint16_t>(value);
        value = (value + kStep) % (std::uint32_t{std::numeric_limits<std::uint16_t>::max()} + 1);
    }
    if (count >= 2) {
        values.at(0) = 0;
        values.at(1) = std::numeric_limits<std::uint16_t>::max();
    }
    return values;
}

struct StbiFree
{
    void operator()(stbi_us* values) const noexcept { stbi_image_free(values); }
};

/// 16bit の PNG を読み直した結果
struct Decoded16
{
    int width = 0;
    int height = 0;
    int components = 0;
    std::vector<std::uint16_t> values;
};

/// 16bit の PNG のバイト列を、ファイルのままの値の数で読む。読めなければ空
Decoded16 decode16(std::span<const std::uint8_t> png)
{
    Decoded16 decoded;
    const std::unique_ptr<stbi_us, StbiFree> values(
        stbi_load_16_from_memory(png.data(),
                                 static_cast<int>(png.size()),
                                 &decoded.width,
                                 &decoded.height,
                                 &decoded.components,
                                 0));
    if (values) {
        const std::size_t count = static_cast<std::size_t>(decoded.width) * decoded.height
                                  * decoded.components;
        const std::span<const stbi_us> view(values.get(), count);
        decoded.values.assign(view.begin(), view.end());
    }
    return decoded;
}

/// IHDR のビット深度（先頭から 24 バイト目）と色の種類（25 バイト目）
constexpr std::size_t kBitDepthAt = 24;
constexpr std::size_t kColorTypeAt = 25;
constexpr std::uint8_t kColorTypeGray = 0;
constexpr std::uint8_t kColorTypeRgba = 6;

/// sRGB チャンク：長さ 1、"sRGB"、perceptual（0）、CRC
constexpr std::string_view kSrgbChunk{"\x00\x00\x00\x01sRGB\x00\xAE\xCE\x1C\xE9", 13};

std::string_view asText(std::span<const std::uint8_t> bytes)
{
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): バイト列を文字として探す
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

/// PNG を読む。読めなければ空の画像
ppa3d::test::Image loadOrEmpty(const std::filesystem::path& path)
{
    return ppa3d::test::loadPng(path).value_or(ppa3d::test::Image{});
}

std::string readFile(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

/// テストごとの空のフォルダ（日本語を含む名前）。終わったら消す
class PngWriterTest : public testing::Test
{
protected:
    void SetUp() override
    {
        const std::string test_name = testing::UnitTest::GetInstance()->current_test_info()->name();
        m_folder = std::filesystem::temp_directory_path() / ("ppa3d-png-" + test_name)
                   / std::filesystem::path(u8"書き出し");
        std::filesystem::remove_all(m_folder.parent_path());
        std::filesystem::create_directories(m_folder);
    }
    void TearDown() override
    {
        std::error_code ignored;
        std::filesystem::remove_all(m_folder.parent_path(), ignored);
    }

    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return m_folder; }
    [[nodiscard]] std::ptrdiff_t fileCount() const
    {
        return std::distance(std::filesystem::directory_iterator(m_folder),
                             std::filesystem::directory_iterator());
    }

private:
    std::filesystem::path m_folder;
};

} // namespace

TEST_F(PngWriterTest, WritesTheSamePixels)
{
    const ImageRgba8 image = makeImage();
    const std::filesystem::path path = folder() / std::filesystem::path(u8"ロボット_体.png");
    ASSERT_TRUE(writePng(path, image).ok());

    const ppa3d::test::Image loaded = loadOrEmpty(path);
    EXPECT_EQ(loaded.width, kWidth);
    EXPECT_EQ(loaded.height, kHeight);
    EXPECT_EQ(loaded.rgba, image.pixels); // 8bit のまま、変換しない
    EXPECT_EQ(fileCount(), 1);            // 一時ファイルを残さない
}

TEST_F(PngWriterTest, MarksTheColorsAsSrgb)
{
    const std::filesystem::path path = folder() / "srgb.png";
    ASSERT_TRUE(writePng(path, makeImage()).ok());
    // 長さ 1、"sRGB"、perceptual（0）、CRC。画像のデータ（IDAT）より前に要る
    constexpr std::string_view kChunk{"\x00\x00\x00\x01sRGB\x00\xAE\xCE\x1C\xE9", 13};
    const std::string bytes = readFile(path);
    const std::size_t found = bytes.find(kChunk);
    ASSERT_NE(found, std::string::npos);
    EXPECT_LT(found, bytes.find("IDAT"));
}

TEST_F(PngWriterTest, ReplacesAnExistingFile)
{
    const std::filesystem::path path = folder() / "texture.png";
    ASSERT_TRUE(writePng(path, makeImage(0)).ok());
    const ImageRgba8 second = makeImage(100);
    ASSERT_TRUE(writePng(path, second).ok());
    const ppa3d::test::Image loaded = loadOrEmpty(path);
    EXPECT_EQ(loaded.rgba, second.pixels);
}

TEST_F(PngWriterTest, KeepsTheExistingFileWhenItCannotBeReplaced)
{
    const std::filesystem::path path = folder() / "read-only.png";
    ASSERT_TRUE(writePng(path, makeImage(0)).ok());
    const std::string before = readFile(path);
    std::filesystem::permissions(path,
                                 std::filesystem::perms::owner_write
                                     | std::filesystem::perms::group_write
                                     | std::filesystem::perms::others_write,
                                 std::filesystem::perm_options::remove);
    const auto error = writePng(path, makeImage(100));
    std::filesystem::permissions(path,
                                 std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::add);
    EXPECT_EQ(error.code, ExportErrorCode::ReplaceFailed);
    EXPECT_EQ(readFile(path), before);
    EXPECT_EQ(fileCount(), 1);
}

TEST_F(PngWriterTest, ReportsAMissingFolder)
{
    const auto error = writePng(folder() / "missing" / "texture.png", makeImage());
    EXPECT_EQ(error.code, ExportErrorCode::CreateFailed);
    EXPECT_FALSE(error.detail.empty());
}

TEST_F(PngWriterTest, RejectsAnInvalidImage)
{
    ImageRgba8 image = makeImage();
    image.pixels.pop_back();
    EXPECT_EQ(writePng(folder() / "broken.png", image).code, ExportErrorCode::InvalidImage);
    EXPECT_EQ(writePng(folder() / "empty.png", ImageRgba8{}).code, ExportErrorCode::InvalidImage);
    EXPECT_EQ(fileCount(), 0);
}

TEST(PngWriter16Test, EncodesRgbaWithoutLosingPrecision)
{
    const std::vector<std::uint16_t> values = makeValues16(std::size_t{kWidth} * kHeight * 4);
    std::vector<std::uint8_t> png;
    ASSERT_TRUE(encodePng16(PngSource16{.width = kWidth,
                                        .height = kHeight,
                                        .components = 4,
                                        .pixels = values,
                                        .srgb = false},
                            png)
                    .ok());

    ASSERT_GT(png.size(), kColorTypeAt);
    EXPECT_EQ(png.at(kBitDepthAt), 16);
    EXPECT_EQ(png.at(kColorTypeAt), kColorTypeRgba);
    const Decoded16 decoded = decode16(png);
    EXPECT_EQ(decoded.width, static_cast<int>(kWidth));
    EXPECT_EQ(decoded.height, static_cast<int>(kHeight));
    EXPECT_EQ(decoded.components, 4);
    EXPECT_EQ(decoded.values, values); // 上位・下位のバイトの順も含めて同じ
    EXPECT_EQ(asText(png).find(kSrgbChunk), std::string_view::npos);
}

TEST(PngWriter16Test, EncodesGray)
{
    const std::vector<std::uint16_t> values = makeValues16(std::size_t{kWidth} * kHeight);
    std::vector<std::uint8_t> png;
    ASSERT_TRUE(encodePng16(PngSource16{.width = kWidth,
                                        .height = kHeight,
                                        .components = 1,
                                        .pixels = values,
                                        .srgb = false},
                            png)
                    .ok());

    ASSERT_GT(png.size(), kColorTypeAt);
    EXPECT_EQ(png.at(kBitDepthAt), 16);
    EXPECT_EQ(png.at(kColorTypeAt), kColorTypeGray);
    const Decoded16 decoded = decode16(png);
    EXPECT_EQ(decoded.components, 1);
    EXPECT_EQ(decoded.values, values);
}

TEST(PngWriter16Test, MarksTheColorsAsSrgbWhenAsked)
{
    const std::vector<std::uint16_t> values = makeValues16(std::size_t{kWidth} * kHeight * 4);
    std::vector<std::uint8_t> png;
    ASSERT_TRUE(encodePng16(PngSource16{.width = kWidth,
                                        .height = kHeight,
                                        .components = 4,
                                        .pixels = values,
                                        .srgb = true},
                            png)
                    .ok());
    const std::string_view text = asText(png);
    const std::size_t found = text.find(kSrgbChunk);
    ASSERT_NE(found, std::string_view::npos);
    EXPECT_LT(found, text.find("IDAT")); // 画像のデータより前に要る
}

TEST(PngWriter16Test, RejectsAnInvalidImage)
{
    std::vector<std::uint16_t> values = makeValues16(std::size_t{kWidth} * kHeight * 4);
    std::vector<std::uint8_t> png;
    const auto encode = [&png](std::uint32_t width,
                               std::uint32_t components,
                               std::span<const std::uint16_t> pixels) {
        return encodePng16(PngSource16{.width = width,
                                       .height = kHeight,
                                       .components = components,
                                       .pixels = pixels,
                                       .srgb = false},
                           png)
            .code;
    };
    EXPECT_EQ(encode(kWidth, 4, std::span(values).first(values.size() - 1)),
              ExportErrorCode::InvalidImage);
    EXPECT_EQ(encode(kWidth, 3, std::span(values).first(std::size_t{kWidth} * kHeight * 3)),
              ExportErrorCode::InvalidImage); // RGB は扱わない
    EXPECT_EQ(encode(0, 4, {}), ExportErrorCode::InvalidImage);
    EXPECT_TRUE(png.empty());
}
