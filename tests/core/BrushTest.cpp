// ブラシの半径を [ ] で変える（#80、ADR-042）

#include "core/Brush.h"

#include <gtest/gtest.h>

#include <limits>

namespace {

using ppa3d::core::Brush;
using ppa3d::core::clampBrushRadius;
using ppa3d::core::kDefaultBrushRadius;
using ppa3d::core::kMaxBrushRadius;
using ppa3d::core::kMinBrushRadius;
using ppa3d::core::stepBrushRadius;

} // namespace

TEST(BrushTest, DefaultRadiusIsInRange)
{
    EXPECT_GE(kDefaultBrushRadius, kMinBrushRadius);
    EXPECT_LE(kDefaultBrushRadius, kMaxBrushRadius);
    EXPECT_EQ(Brush{}.radius, kDefaultBrushRadius);
}

TEST(BrushTest, ClampKeepsRadiusInRange)
{
    EXPECT_EQ(clampBrushRadius(0.0F), kMinBrushRadius);
    EXPECT_EQ(clampBrushRadius(-3.0F), kMinBrushRadius);
    EXPECT_EQ(clampBrushRadius(kMaxBrushRadius * 2.0F), kMaxBrushRadius);
    EXPECT_EQ(clampBrushRadius(40.0F), 40.0F);
    EXPECT_EQ(clampBrushRadius(std::numeric_limits<float>::quiet_NaN()), kDefaultBrushRadius);
}

TEST(BrushTest, StepScalesAndRounds)
{
    // 1 段で 1.25 倍・1.25 分の 1 にして、整数に丸める
    EXPECT_EQ(stepBrushRadius(Brush{.radius = 25.0F}, 1), 31.0F);
    EXPECT_EQ(stepBrushRadius(Brush{.radius = 25.0F}, -1), 20.0F);
    EXPECT_EQ(stepBrushRadius(Brush{.radius = 20.0F}, 2), 31.0F);
    EXPECT_EQ(stepBrushRadius(Brush{.radius = 25.0F}, 0), 25.0F);
}

TEST(BrushTest, SmallRadiusChangesByAtLeastOnePixel)
{
    EXPECT_EQ(stepBrushRadius(Brush{.radius = 1.0F}, 1), 2.0F);
    EXPECT_EQ(stepBrushRadius(Brush{.radius = 2.0F}, 1), 3.0F);
    EXPECT_EQ(stepBrushRadius(Brush{.radius = 2.0F}, -1), 1.0F);
}

TEST(BrushTest, StepStopsAtTheLimits)
{
    EXPECT_EQ(stepBrushRadius(Brush{.radius = kMinBrushRadius}, -1), kMinBrushRadius);
    EXPECT_EQ(stepBrushRadius(Brush{.radius = kMaxBrushRadius}, 1), kMaxBrushRadius);
    EXPECT_EQ(stepBrushRadius(Brush{.radius = kDefaultBrushRadius}, 1000), kMaxBrushRadius);
    EXPECT_EQ(stepBrushRadius(Brush{.radius = kDefaultBrushRadius}, std::numeric_limits<int>::min()),
              kMinBrushRadius);
}

TEST(BrushTest, StepUpThenDownReturnsNearTheStart)
{
    // [ と ] を交互に押しても、大きさが離れていかない（最大で止まらない範囲で）
    const float largest = kMaxBrushRadius / ppa3d::core::kBrushRadiusStep;
    for (int pixels = 1; static_cast<float>(pixels) <= largest; ++pixels) {
        const auto radius = static_cast<float>(pixels);
        const float larger = stepBrushRadius(Brush{.radius = radius}, 1);
        const float back = stepBrushRadius(Brush{.radius = larger}, -1);
        EXPECT_NEAR(back, radius, 1.0F) << "radius " << radius;
    }
}
