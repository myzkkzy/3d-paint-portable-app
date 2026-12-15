// ストロークを一定間隔のスタンプに補間する（#83、ADR-045）

#include "core/StrokeInterpolator.h"
#include "core/Brush.h"
#include "core/StrokeSample.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <cstddef>
#include <limits>
#include <optional>
#include <vector>

namespace {

using ppa3d::core::BrushStamp;
using ppa3d::core::brushStampSpacing;
using ppa3d::core::StrokeInterpolator;
using ppa3d::core::StrokeSample;

/// 間隔が 5 ピクセルになる半径
constexpr float kRadius = 20.0F;
constexpr float kSpacing = 5.0F;
constexpr float kTolerance = 1e-3F;

StrokeSample sampleAt(glm::vec2 position)
{
    StrokeSample sample;
    sample.pos = position;
    return sample;
}

/// points を順に入力したストロークのスタンプ（始点と終点を含む）
std::vector<BrushStamp> strokeThrough(const std::vector<glm::vec2>& points, float radius)
{
    StrokeInterpolator interpolator;
    std::vector<BrushStamp> result{interpolator.begin(sampleAt(points.front()), radius)};
    for (std::size_t i = 1; i < points.size(); ++i) {
        const std::vector<BrushStamp> stamps = interpolator.moveTo(sampleAt(points.at(i)));
        result.insert(result.end(), stamps.begin(), stamps.end());
    }
    if (const std::optional<BrushStamp> last = interpolator.finish()) {
        result.push_back(*last);
    }
    return result;
}

/// 隣り合うスタンプの距離の最大
float largestGap(const std::vector<BrushStamp>& stamps)
{
    float gap = 0.0F;
    for (std::size_t i = 1; i < stamps.size(); ++i) {
        gap = glm::max(gap, glm::distance(stamps.at(i - 1).center, stamps.at(i).center));
    }
    return gap;
}

} // namespace

TEST(StrokeInterpolatorTest, SpacingIsProportionalToTheRadius)
{
    EXPECT_FLOAT_EQ(brushStampSpacing(kRadius), kSpacing);
    EXPECT_FLOAT_EQ(brushStampSpacing(kRadius * 2.0F), kSpacing * 2.0F);
    // 小さいブラシでも 1 ピクセルより詰めない。NaN も下限にする
    EXPECT_FLOAT_EQ(brushStampSpacing(1.0F), 1.0F);
    EXPECT_FLOAT_EQ(brushStampSpacing(std::numeric_limits<float>::quiet_NaN()), 1.0F);
}

TEST(StrokeInterpolatorTest, FillsAMoveWithEvenlySpacedStamps)
{
    const auto stamps = strokeThrough({{0.0F, 0.0F}, {12.0F, 0.0F}}, kRadius);
    // 始点、5、10 と、離した所（端数）
    const std::vector<float> expected{0.0F, 5.0F, 10.0F, 12.0F};
    ASSERT_EQ(stamps.size(), expected.size());
    for (std::size_t i = 0; i < stamps.size(); ++i) {
        EXPECT_NEAR(stamps.at(i).center.x, expected.at(i), kTolerance) << "stamp " << i;
        EXPECT_EQ(stamps.at(i).radius, kRadius);
    }
}

TEST(StrokeInterpolatorTest, FastMovesLeaveNoGaps)
{
    // 画面の端から端までを 1 回の入力で動かしても、間隔より離れない（一番小さいブラシでも）
    const std::vector<glm::vec2> points{{0.0F, 0.0F}, {3840.0F, 2160.0F}};
    for (const float radius :
         {ppa3d::core::kMinBrushRadius, kRadius, ppa3d::core::kMaxBrushRadius}) {
        const auto stamps = strokeThrough(points, radius);
        EXPECT_LE(largestGap(stamps), brushStampSpacing(radius) + kTolerance)
            << "radius " << radius;
        EXPECT_NEAR(glm::distance(stamps.back().center, points.back()), 0.0F, kTolerance);
    }
}

TEST(StrokeInterpolatorTest, StampsDoNotDependOnHowTheInputIsSplit)
{
    // 同じ線を 1 回で動かしても、間隔より細かく分けて動かしても、同じ所に当てる（端数を持ち越す）
    constexpr int kSteps = 50;
    constexpr float kStep = 1.25F; // 2 進数でちょうど表せる（丸めで数が変わらない）
    std::vector<glm::vec2> slow;
    for (int i = 0; i <= kSteps; ++i) {
        slow.emplace_back(kStep * static_cast<float>(i), 0.0F);
    }
    const auto expected = strokeThrough({slow.front(), slow.back()}, kRadius);
    const auto actual = strokeThrough(slow, kRadius);
    ASSERT_EQ(actual.size(), expected.size());
    for (std::size_t i = 0; i < actual.size(); ++i) {
        EXPECT_NEAR(actual.at(i).center.x, expected.at(i).center.x, kTolerance) << "stamp " << i;
    }
}

TEST(StrokeInterpolatorTest, FollowsTheCorner)
{
    // 角を曲がるときは、角を切らずに折れ線の上に並べる：(3, 0) で曲がり、道のり 5 は (3, 2)
    const auto stamps = strokeThrough({{0.0F, 0.0F}, {3.0F, 0.0F}, {3.0F, 4.0F}}, kRadius);
    ASSERT_EQ(stamps.size(), 3U);
    EXPECT_NEAR(stamps.at(1).center.x, 3.0F, kTolerance);
    EXPECT_NEAR(stamps.at(1).center.y, 2.0F, kTolerance);
    EXPECT_NEAR(stamps.at(2).center.y, 4.0F, kTolerance);
}

TEST(StrokeInterpolatorTest, ClickWithoutMovingStampsOnce)
{
    EXPECT_EQ(strokeThrough({{7.0F, 8.0F}, {7.0F, 8.0F}}, kRadius).size(), 1U);
}

TEST(StrokeInterpolatorTest, IgnoresNonFinitePositions)
{
    constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
    constexpr float kInfinity = std::numeric_limits<float>::infinity();
    const auto stamps = strokeThrough({{0.0F, 0.0F}, {kNan, 0.0F}, {kInfinity, 0.0F}, {5.5F, 0.0F}},
                                      kRadius);
    ASSERT_EQ(stamps.size(), 3U);
    EXPECT_NEAR(stamps.at(1).center.x, 5.0F, kTolerance);
    EXPECT_NEAR(stamps.at(2).center.x, 5.5F, kTolerance);
}

TEST(StrokeInterpolatorTest, BeginStartsANewStroke)
{
    // 前のストロークの端数を持ち越さない（持ち越すと、次の移動で間隔に届いてしまう）
    constexpr glm::vec2 kShortMove{kSpacing - 1.0F, 0.0F};
    constexpr glm::vec2 kSecondStart{100.0F, 0.0F};
    StrokeInterpolator interpolator;
    static_cast<void>(interpolator.begin(sampleAt(glm::vec2(0.0F)), kRadius));
    static_cast<void>(interpolator.moveTo(sampleAt(kShortMove)));
    const BrushStamp first = interpolator.begin(sampleAt(kSecondStart), kRadius);
    EXPECT_EQ(first.center, kSecondStart);
    EXPECT_TRUE(interpolator.moveTo(sampleAt(kSecondStart + kShortMove)).empty());
}
