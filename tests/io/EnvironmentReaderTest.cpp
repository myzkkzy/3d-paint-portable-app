// 環境光の HDRI（Radiance HDR、.hdr）の読み込み（#107、ADR-073）

#include "io/EnvironmentReader.h"
#include "core/Lighting.h"

#include <gtest/gtest.h>

#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace {

using ppa3d::core::EnvironmentImage;
using ppa3d::io::readEnvironmentImage;

/// 今のテストの名前の一時ファイル（ctest が並列に実行してもぶつからないように）。終わりに消す
class TempFile
{
public:
    explicit TempFile(std::string_view extension)
    {
        const ::testing::TestInfo* info = ::testing::UnitTest::GetInstance()->current_test_info();
        std::string name = std::string("ppa3d-hdr-") + info->test_suite_name() + "." + info->name();
        std::ranges::replace(name, '/', '_');
        m_path = std::filesystem::temp_directory_path() / (name + std::string(extension));
    }
    ~TempFile()
    {
        std::error_code error;
        std::filesystem::remove(m_path, error);
    }
    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;
    TempFile(TempFile&&) = delete;
    TempFile& operator=(TempFile&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const { return m_path; }

private:
    std::filesystem::path m_path;
};

void writeBytes(const std::filesystem::path& path, std::string_view bytes)
{
    std::ofstream file(path, std::ios::binary);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

/// 1 画素の RGBE（値 = 仮数 × 2^(指数 − 136)。指数 129 なら 仮数 ÷ 128）
std::string rgbe(std::uint8_t red, std::uint8_t green, std::uint8_t blue, std::uint8_t exponent)
{
    return {static_cast<char>(red),
            static_cast<char>(green),
            static_cast<char>(blue),
            static_cast<char>(exponent)};
}

} // namespace

TEST(EnvironmentReaderTest, ReadsTheBundledHdri)
{
    // 同梱の Studio Small 09（1024 × 512）。平均の明るさは 0.85 ほどで、ランプの所は 100 を超える
    const std::optional<EnvironmentImage> loaded = readEnvironmentImage(PPA3D_ENVIRONMENT_FILE);
    ASSERT_TRUE(loaded.has_value());
    const EnvironmentImage image = loaded.value_or(EnvironmentImage{});
    constexpr std::uint32_t kWidth = 1024;
    constexpr std::uint32_t kHeight = 512;
    EXPECT_EQ(image.width, kWidth);
    EXPECT_EQ(image.height, kHeight);
    ASSERT_TRUE(ppa3d::core::isValid(image));
    float brightest = 0.0F;
    for (const glm::vec3& pixel : image.pixels) {
        EXPECT_GE(std::min({pixel.r, pixel.g, pixel.b}), 0.0F);
        brightest = std::max({brightest, pixel.r, pixel.g, pixel.b});
    }
    constexpr float kLampRadiance = 100.0F;
    EXPECT_GT(brightest, kLampRadiance);
}

TEST(EnvironmentReaderTest, ReadsFlatRgbeValuesExactly)
{
    // 幅 8 未満の行は圧縮しない（画素ごとに RGBE の 4 バイト）。上の行から並ぶ
    const TempFile file(".hdr");
    constexpr std::uint8_t kExponentOne = 129; // 仮数 128 で 1.0
    constexpr std::uint8_t kOne = 128;
    constexpr std::uint8_t kHalf = 64;
    constexpr std::uint8_t kQuarter = 32;
    std::string bytes = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 2\n";
    bytes += rgbe(kOne, kHalf, kQuarter, kExponentOne);   // (1, 0.5, 0.25)
    bytes += rgbe(kOne, kOne, kOne, kExponentOne + 2);    // (4, 4, 4)
    bytes += rgbe(0, 0, 0, 0);                            // 黒
    bytes += rgbe(kHalf, kHalf, kHalf, kExponentOne - 1); // (0.25, 0.25, 0.25)
    writeBytes(file.path(), bytes);

    const std::optional<EnvironmentImage> loaded = readEnvironmentImage(file.path());
    ASSERT_TRUE(loaded.has_value());
    const EnvironmentImage image = loaded.value_or(EnvironmentImage{});
    ASSERT_EQ(image.width, 2U);
    ASSERT_EQ(image.height, 2U);
    const std::array<glm::vec3, 4> expected{glm::vec3(1.0F, 0.5F, 0.25F),
                                            glm::vec3(4.0F),
                                            glm::vec3(0.0F),
                                            glm::vec3(0.25F)};
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(image.pixels.at(i), expected.at(i)) << "pixel " << i;
    }
}

TEST(EnvironmentReaderTest, RejectsMissingAndBrokenFiles)
{
    EXPECT_FALSE(readEnvironmentImage(std::filesystem::path(PPA3D_ENVIRONMENT_FILE) += ".missing")
                     .has_value());
    const TempFile empty(".hdr");
    writeBytes(empty.path(), "");
    EXPECT_FALSE(readEnvironmentImage(empty.path()).has_value());
    // PNG など HDR でないものは読まない
    const TempFile broken(".hdr");
    writeBytes(broken.path(), "\x89PNG\r\n\x1a\nnot an hdr image");
    EXPECT_FALSE(readEnvironmentImage(broken.path()).has_value());
}
