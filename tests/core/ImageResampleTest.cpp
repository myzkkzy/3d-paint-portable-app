// 画像の大きさを変える（#110、ADR-076）

#include "core/ImageResample.h"

#include <gtest/gtest.h>

#include <glm/vec4.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace {

using ppa3d::core::ImageSize;

constexpr float kTolerance = 1e-5F;

/// 1 成分の画像 values を target の大きさにする
std::vector<float> resample(ImageSize source, const std::vector<float>& values, ImageSize target)
{
    std::vector<float> result(std::size_t{target.width} * target.height, -1.0F);
    ppa3d::core::resampleImage(
        source,
        target,
        [&](std::uint32_t row_index, std::span<glm::vec4> row) {
            std::size_t index = std::size_t{row_index} * source.width;
            for (glm::vec4& pixel : row) {
                pixel = glm::vec4(values.at(index));
                ++index;
            }
        },
        [&](std::uint32_t row_index, std::span<const glm::vec4> row) {
            std::size_t index = std::size_t{row_index} * target.width;
            for (const glm::vec4& pixel : row) {
                result.at(index) = pixel.x;
                ++index;
            }
        });
    return result;
}

void expectNear(const std::vector<float>& actual, const std::vector<float>& expected)
{
    ASSERT_EQ(actual.size(), expected.size());
    for (std::size_t i = 0; i < actual.size(); ++i) {
        EXPECT_NEAR(actual.at(i), expected.at(i), kTolerance) << "index " << i;
    }
}

} // namespace

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers): 画素の値は、そのまま並べたほうが読みやすい

TEST(ImageResampleTest, KeepsAnImageOfTheSameSize)
{
    const std::vector<float> values{0.0F, 0.1F, 0.2F, 0.3F, 0.4F, 0.5F};
    EXPECT_EQ(resample({.width = 3, .height = 2}, values, {.width = 3, .height = 2}), values);
}

TEST(ImageResampleTest, AveragesTheAreaWhenShrinking)
{
    const std::vector<float> values{0.0F, 1.0F, 2.0F, 3.0F, 4.0F, 5.0F, 6.0F, 7.0F};
    expectNear(resample({.width = 4, .height = 2}, values, {.width = 2, .height = 1}), {2.5F, 4.5F});
    // 割り切れない大きさ：3 画素 → 2 画素（真ん中の画素は半分ずつ）
    expectNear(resample({.width = 3, .height = 1}, {0.0F, 3.0F, 6.0F}, {.width = 2, .height = 1}),
               {1.0F, 5.0F});
}

TEST(ImageResampleTest, InterpolatesWhenEnlarging)
{
    // 画素の中心どうしを合わせ、端の外は端の画素とみなす
    expectNear(resample({.width = 2, .height = 1}, {0.0F, 1.0F}, {.width = 4, .height = 1}),
               {0.0F, 0.25F, 0.75F, 1.0F});
    expectNear(resample({.width = 1, .height = 2}, {0.0F, 1.0F}, {.width = 1, .height = 4}),
               {0.0F, 0.25F, 0.75F, 1.0F});
}

TEST(ImageResampleTest, ShrinksAndEnlargesAtOnce)
{
    expectNear(resample({.width = 4, .height = 1},
                        {0.0F, 2.0F, 4.0F, 6.0F},
                        {.width = 2, .height = 2}),
               {1.0F, 5.0F, 1.0F, 5.0F});
}

TEST(ImageResampleTest, KeepsAConstantAtAnySize)
{
    constexpr float kValue = 0.3F;
    for (const std::uint32_t size : {1U, 5U, 7U, 64U, 100U}) {
        const std::vector<float> result = resample({.width = 7, .height = 5},
                                                   std::vector<float>(35, kValue),
                                                   {.width = size, .height = size});
        EXPECT_TRUE(std::ranges::all_of(result, [](float value) {
            return std::abs(value - kValue) < kTolerance;
        })) << size;
    }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
