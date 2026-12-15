// 描画テストの画像の読み書きと比較（#28）。GPU を使わないので CI でも実行する

#include "render/Image.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>

namespace {

using ppa3d::test::compareImages;
using ppa3d::test::Image;
using ppa3d::test::ImageComparison;
using ppa3d::test::ImageTolerance;
using ppa3d::test::loadPng;
using ppa3d::test::savePng;

/// 画素の色（不透明）
struct Rgb
{
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;
};

constexpr std::uint32_t kSize = 4;   // 4×4 = 16 画素
constexpr std::size_t kChannels = 4; // RGBA
constexpr std::uint8_t kGray = 128;
constexpr std::uint8_t kOpaque = 255;
constexpr Rgb kGrayColor{.red = kGray, .green = kGray, .blue = kGray};
constexpr Rgb kRed{.red = kOpaque};
constexpr Rgb kBlack{};
constexpr std::size_t kMarkedPixel = 5;

/// 全体が 1 色の画像
Image solidImage(Rgb color, std::uint32_t size = kSize)
{
    Image image;
    image.width = size;
    image.height = size;
    for (std::size_t i = 0; i < image.pixelCount(); ++i) {
        image.rgba.insert(image.rgba.end(), {color.red, color.green, color.blue, kOpaque});
    }
    return image;
}

/// index 番目の画素の色を変える
void setPixel(Image& image, std::size_t index, Rgb color)
{
    const std::size_t offset = index * kChannels;
    image.rgba.at(offset) = color.red;
    image.rgba.at(offset + 1) = color.green;
    image.rgba.at(offset + 2) = color.blue;
}

/// テストで作るファイルの置き場所（RAII。終わったら消す）
/// 今のテストの名前（スイート名.テスト名。/ は _ にする）。一時フォルダの名前に使い、
/// ctest が並列に実行しても、ほかのテストのフォルダとぶつからないようにする
std::string currentTestName()
{
    const ::testing::TestInfo* info = ::testing::UnitTest::GetInstance()->current_test_info();
    std::string name = std::string(info->test_suite_name()) + "." + info->name();
    std::ranges::replace(name, '/', '_');
    return name;
}

class TempDir
{
public:
    TempDir()
        : m_path(std::filesystem::temp_directory_path() / ("ppa3d-image-test-" + currentTestName()))
    {
        std::filesystem::remove_all(m_path);
        std::filesystem::create_directories(m_path);
    }
    ~TempDir()
    {
        try {
            std::error_code ignored;
            std::filesystem::remove_all(m_path, ignored);
            // NOLINTNEXTLINE(bugprone-empty-catch): デストラクタから例外を出さない。消せなくてもテストは続ける
        } catch (...) {
        }
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    TempDir(TempDir&&) = delete;
    TempDir& operator=(TempDir&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return m_path; }

private:
    std::filesystem::path m_path;
};

} // namespace

TEST(ImageTest, IdenticalImagesMatch)
{
    const Image image = solidImage(kGrayColor);
    const ImageComparison result = compareImages(image, image, ImageTolerance{});
    EXPECT_TRUE(result.matches);
    EXPECT_EQ(result.maxChannelDiff, 0);
    EXPECT_EQ(result.mismatchedPixels, 0U);
    EXPECT_EQ(result.totalPixels, kSize * kSize);
}

TEST(ImageTest, IgnoresDifferenceWithinChannelTolerance)
{
    const Image expected = solidImage(kGrayColor);
    Image actual = expected;
    setPixel(actual, 0, Rgb{.red = kGray + 2, .green = kGray - 2, .blue = kGray});
    EXPECT_TRUE(compareImages(expected, actual, ImageTolerance{.channel = 2}).matches);

    const ImageComparison strict = compareImages(expected, actual, ImageTolerance{.channel = 1});
    EXPECT_FALSE(strict.matches);
    EXPECT_EQ(strict.maxChannelDiff, 2);
    EXPECT_EQ(strict.mismatchedPixels, 1U);
}

TEST(ImageTest, AllowsMismatchedPixelsUpToRatio)
{
    const Image expected = solidImage(kGrayColor);
    Image actual = expected;
    setPixel(actual, 0, kRed);
    setPixel(actual, 1, kRed);
    // 16 画素中 2 画素（12.5%）が違う
    EXPECT_TRUE(compareImages(expected, actual, ImageTolerance{.mismatchRatio = 0.125}).matches);
    EXPECT_FALSE(compareImages(expected, actual, ImageTolerance{.mismatchRatio = 0.1}).matches);
}

TEST(ImageTest, ComparesAlpha)
{
    const Image expected = solidImage(kGrayColor);
    Image actual = expected;
    actual.rgba.at(3) = 0;
    EXPECT_FALSE(compareImages(expected, actual, ImageTolerance{}).matches);
}

TEST(ImageTest, FailsWhenSizesDiffer)
{
    const ImageComparison result = compareImages(solidImage(kGrayColor, kSize),
                                                 solidImage(kGrayColor, kSize / 2),
                                                 ImageTolerance{.channel = 255,
                                                                .mismatchRatio = 1.0});
    EXPECT_FALSE(result.matches);
    EXPECT_FALSE(result.sizeMatches);
    EXPECT_TRUE(result.diff.rgba.empty());
}

TEST(ImageTest, DiffImageMarksMismatchedPixelsRed)
{
    const Image expected = solidImage(kGrayColor);
    Image actual = expected;
    setPixel(actual, kMarkedPixel, kBlack);
    const ImageComparison result = compareImages(expected, actual, ImageTolerance{});
    ASSERT_EQ(result.diff.rgba.size(), expected.rgba.size());
    // 違う画素は赤
    const std::size_t marked = kMarkedPixel * kChannels;
    EXPECT_EQ(result.diff.rgba.at(marked), kOpaque);
    EXPECT_EQ(result.diff.rgba.at(marked + 1), 0);
    EXPECT_EQ(result.diff.rgba.at(marked + 2), 0);
    // 同じ画素は期待の画像を暗くした灰色（明るさ 1/3）
    EXPECT_EQ(result.diff.rgba.at(0), kGray / 3);
    EXPECT_EQ(result.diff.rgba.at(1), kGray / 3);
    EXPECT_EQ(result.diff.rgba.at(3), kOpaque);
}

TEST(ImageTest, SavesAndLoadsPng)
{
    const TempDir dir;
    Image image = solidImage(Rgb{.red = kGray, .green = kGray / 2, .blue = kGray / 4});
    setPixel(image, 3, Rgb{.red = 1, .green = 2, .blue = 3});
    const std::filesystem::path path = dir.path() / "sub" / "image.png"; // フォルダも作る
    ASSERT_TRUE(savePng(path, image));

    // 読めなければ空の画像になり、下の比較で失敗する
    const Image result = loadPng(path).value_or(Image{});
    EXPECT_EQ(result.width, image.width);
    EXPECT_EQ(result.height, image.height);
    EXPECT_EQ(result.rgba, image.rgba);
}

TEST(ImageTest, LoadFailsForMissingOrBrokenFile)
{
    const TempDir dir;
    EXPECT_FALSE(loadPng(dir.path() / "missing.png").has_value());

    const std::filesystem::path broken = dir.path() / "broken.png";
    std::ofstream(broken) << "not a png";
    EXPECT_FALSE(loadPng(broken).has_value());
}

TEST(ImageTest, SaveFailsForEmptyImage)
{
    const TempDir dir;
    EXPECT_FALSE(savePng(dir.path() / "empty.png", Image{}));
}
