// PNG（8bit）の書き出し（#86、ADR-048）

#include "io/PngWriter.h"
#include "core/Image.h"
#include "render/Image.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

namespace {

using ppa3d::core::ImageRgba8;
using ppa3d::io::ExportErrorCode;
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
