// sRGB とリニアの変換（ADR-012）

#include "core/ColorSpace.h"

#include <gtest/gtest.h>

using ppa3d::core::linearToSrgb;
using ppa3d::core::srgbToLinear;

TEST(ColorSpaceTest, ConvertsKnownValues)
{
    constexpr float kTolerance = 1e-4F;
    EXPECT_EQ(srgbToLinear(0.0F), 0.0F);
    EXPECT_NEAR(srgbToLinear(1.0F), 1.0F, kTolerance);
    EXPECT_NEAR(srgbToLinear(0.5F), 0.21404F, kTolerance);
    EXPECT_NEAR(linearToSrgb(0.5F), 0.73536F, kTolerance);
}

TEST(ColorSpaceTest, RoundTripKeepsEvery8BitValue)
{
    constexpr int kMax = 255;
    constexpr float kHalfStep = 0.5F;
    for (int value = 0; value <= kMax; ++value) {
        const float srgb = static_cast<float>(value) / static_cast<float>(kMax);
        const float back = linearToSrgb(srgbToLinear(srgb)) * static_cast<float>(kMax);
        EXPECT_EQ(static_cast<int>(back + kHalfStep), value);
    }
}
