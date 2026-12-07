// ブラシの半径を [ ] で変える（#80、ADR-042）。不透明度・硬さと、硬さによる濃さの落ち方（#82、ADR-044）

#include "core/Brush.h"

#include <gtest/gtest.h>

#include <glm/vec2.hpp>

#include <array>
#include <limits>

namespace {

using ppa3d::core::Brush;
using ppa3d::core::brushFalloff;
using ppa3d::core::BrushStamp;
using ppa3d::core::clampBrushHardness;
using ppa3d::core::clampBrushOpacity;
using ppa3d::core::clampBrushRadius;
using ppa3d::core::kDefaultBrushRadius;
using ppa3d::core::kMaxBrushRadius;
using ppa3d::core::kMinBrushRadius;
using ppa3d::core::ScreenRect;
using ppa3d::core::stampBounds;
using ppa3d::core::stepBrushRadius;

constexpr glm::vec2 kScreen{200.0F, 100.0F};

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

TEST(BrushTest, OpacityAndHardnessAreClampedToUnit)
{
    EXPECT_EQ(clampBrushOpacity(-0.5F), 0.0F);
    EXPECT_EQ(clampBrushOpacity(2.0F), 1.0F);
    EXPECT_EQ(clampBrushOpacity(0.25F), 0.25F);
    EXPECT_EQ(clampBrushOpacity(std::numeric_limits<float>::quiet_NaN()),
              ppa3d::core::kDefaultBrushOpacity);
    EXPECT_EQ(clampBrushHardness(1.5F), 1.0F);
    EXPECT_EQ(clampBrushHardness(std::numeric_limits<float>::quiet_NaN()),
              ppa3d::core::kDefaultBrushHardness);
}

TEST(BrushTest, FalloffIsFullInsideTheHardPart)
{
    constexpr float kRadius = 100.0F;
    constexpr float kHardness = 0.5F;
    EXPECT_EQ(brushFalloff(0.0F, kRadius, kHardness), 1.0F);
    EXPECT_EQ(brushFalloff(50.0F, kRadius, kHardness), 1.0F);
    // 硬い部分と縁の真ん中で半分
    EXPECT_NEAR(brushFalloff(75.0F, kRadius, kHardness), 0.5F, 1e-5F);
    EXPECT_EQ(brushFalloff(kRadius, kRadius, kHardness), 0.0F);
    EXPECT_EQ(brushFalloff(kRadius * 2.0F, kRadius, kHardness), 0.0F);
}

TEST(BrushTest, FalloffDecreasesTowardTheEdge)
{
    constexpr float kRadius = 40.0F;
    constexpr float kHardness = 0.2F;
    float previous = 1.0F;
    for (int pixels = 0; pixels <= static_cast<int>(kRadius); ++pixels) {
        const float value = brushFalloff(static_cast<float>(pixels), kRadius, kHardness);
        EXPECT_LE(value, previous) << "at " << pixels;
        previous = value;
    }
}

TEST(BrushTest, HardBrushStillSoftensTheLastPixel)
{
    // 硬さ 1 でも、縁の 1 ピクセルはぼかす
    constexpr float kRadius = 10.0F;
    EXPECT_EQ(brushFalloff(8.9F, kRadius, 1.0F), 1.0F);
    const float edge = brushFalloff(9.5F, kRadius, 1.0F);
    EXPECT_GT(edge, 0.0F);
    EXPECT_LT(edge, 1.0F);
    EXPECT_EQ(brushFalloff(1.0F, 0.0F, 1.0F), 0.0F);
}

TEST(BrushTest, StampBoundsContainEveryStampWithAMargin)
{
    constexpr std::array kStamps{
        BrushStamp{.center = glm::vec2(50.0F, 40.0F), .radius = 10.0F},
        BrushStamp{.center = glm::vec2(70.0F, 30.0F), .radius = 4.0F},
    };
    const ScreenRect rect = stampBounds(kStamps, kScreen).value_or(ScreenRect{});
    EXPECT_EQ(rect.min, glm::vec2(39.0F, 25.0F));
    EXPECT_EQ(rect.max, glm::vec2(75.0F, 51.0F));
}

TEST(BrushTest, StampBoundsAreLimitedToTheScreen)
{
    constexpr std::array kStamps{BrushStamp{.center = glm::vec2(0.0F), .radius = 5000.0F}};
    const ScreenRect rect = stampBounds(kStamps, kScreen).value_or(ScreenRect{});
    EXPECT_EQ(rect.min, glm::vec2(-1.0F));
    EXPECT_EQ(rect.max, kScreen + 1.0F);
}

TEST(BrushTest, StampBoundsAreEmptyOutsideTheScreen)
{
    constexpr std::array kLeft{BrushStamp{.center = glm::vec2(-20.0F, 50.0F), .radius = 10.0F}};
    constexpr std::array kBelow{BrushStamp{.center = glm::vec2(50.0F, 120.0F), .radius = 10.0F}};
    EXPECT_FALSE(stampBounds(kLeft, kScreen).has_value());
    EXPECT_FALSE(stampBounds(kBelow, kScreen).has_value());
    EXPECT_FALSE(stampBounds({}, kScreen).has_value());
}
