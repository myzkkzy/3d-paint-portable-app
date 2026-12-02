// glslc で作った SPIR-V（#26）。ビルドの結果を確かめるだけで GPU は使わないので、CI でも実行する

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string_view>
#include <vector>

namespace {

/// SPIR-V の先頭の語（リトルエンディアンで 0x07230203）
constexpr std::uint32_t kSpirvMagic = 0x07230203U;
constexpr std::size_t kWordSize = sizeof(std::uint32_t);

/// 実行ファイルの隣の shaders/ に作られるはずのファイル
constexpr std::array<std::string_view, 2> kShaders{"triangle.vert.spv", "triangle.frag.spv"};

/// SPIR-V のファイルか（32bit の語の並びで、先頭がマジックナンバー）
testing::AssertionResult isSpirvFile(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return testing::AssertionFailure() << path << " is missing";
    }
    const std::vector<char> bytes{std::istreambuf_iterator<char>(file),
                                  std::istreambuf_iterator<char>()};
    if (bytes.size() <= kWordSize || bytes.size() % kWordSize != 0) {
        return testing::AssertionFailure()
               << path << " has " << bytes.size() << " bytes, which is not SPIR-V";
    }
    std::array<char, kWordSize> first_word{};
    std::copy_n(bytes.begin(), kWordSize, first_word.begin());
    if (std::bit_cast<std::uint32_t>(first_word) != kSpirvMagic) {
        return testing::AssertionFailure() << path << " does not start with the SPIR-V magic";
    }
    return testing::AssertionSuccess();
}

} // namespace

TEST(ShaderBuildTest, ProducesSpirvForEachShader)
{
    const std::filesystem::path dir{PPA3D_SHADER_DIR};
    for (const std::string_view name : kShaders) {
        EXPECT_TRUE(isSpirvFile(dir / name));
    }
}
