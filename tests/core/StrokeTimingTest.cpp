// ストロークの応答性の計測（#87、ADR-049）

#include "core/StrokeTiming.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace {

using ppa3d::core::StrokeTiming;
using ppa3d::core::StrokeTimingReport;
using ppa3d::core::summarizeTimings;
using ppa3d::core::TimingClock;
using ppa3d::core::TimingSummary;

/// 1 フレームの出来事の時刻（計測を始めてからのミリ秒）
struct FrameTimes
{
    int begin = 0;
    int end = 0;
    int gpuFinished = 0;
    double gpuMilliseconds = 0.0;
};

/// 計測を始めてから milliseconds ミリ秒後の時刻
TimingClock::time_point at(int milliseconds)
{
    return TimingClock::time_point{} + std::chrono::milliseconds(milliseconds);
}

void drawFrame(StrokeTiming& timing, std::uint64_t timing_id, const FrameTimes& times)
{
    timing.beginFrame(timing_id, at(times.begin));
    timing.endFrame(timing_id, at(times.end), true);
}

void finishOnGpu(StrokeTiming& timing, std::uint64_t timing_id, const FrameTimes& times)
{
    timing.addGpuResult(timing_id, at(times.gpuFinished), times.gpuMilliseconds);
}

} // namespace

TEST(StrokeTimingTest, SummarizesNothingAsZero)
{
    const TimingSummary summary = summarizeTimings({});
    EXPECT_EQ(summary.count, 0U);
    EXPECT_DOUBLE_EQ(summary.max, 0.0);
}

TEST(StrokeTimingTest, PicksMedianAndPercentileFromMeasuredValues)
{
    constexpr int kCount = 100;
    constexpr double kMedian = 50.0;
    constexpr double kP95 = 95.0;
    std::vector<double> values;
    for (int i = kCount; i >= 1; --i) { // 並んでいなくてもよい
        values.push_back(i);
    }
    const TimingSummary summary = summarizeTimings(values);
    EXPECT_EQ(summary.count, static_cast<std::size_t>(kCount));
    EXPECT_DOUBLE_EQ(summary.median, kMedian);
    EXPECT_DOUBLE_EQ(summary.p95, kP95);
    EXPECT_DOUBLE_EQ(summary.max, kCount);

    const TimingSummary single = summarizeTimings({2.0});
    EXPECT_DOUBLE_EQ(single.median, 2.0);
    EXPECT_DOUBLE_EQ(single.p95, 2.0);
}

TEST(StrokeTimingTest, MeasuresFromTheOldestInputOfEachFrame)
{
    constexpr FrameTimes kFirst{.begin = 2, .end = 5, .gpuFinished = 30, .gpuMilliseconds = 12.0};
    constexpr FrameTimes kSecond{.begin = 18, .end = 19, .gpuFinished = 28, .gpuMilliseconds = 4.0};
    constexpr int kOlderInput = 8;
    constexpr int kNewerInput = 15;
    StrokeTiming timing;
    timing.addInput(at(0), 1);
    drawFrame(timing, 1, kFirst);
    timing.addInput(at(kOlderInput), 2);
    timing.addInput(at(kNewerInput), 3);
    drawFrame(timing, 2, kSecond);
    EXPECT_TRUE(timing.isWaitingForGpu());
    finishOnGpu(timing, 1, kFirst);
    finishOnGpu(timing, 2, kSecond);
    EXPECT_FALSE(timing.isWaitingForGpu());

    const StrokeTimingReport report = timing.report();
    EXPECT_EQ(report.stamps, std::size_t{1 + 2 + 3});
    EXPECT_EQ(report.latency.count, 2U);
    EXPECT_DOUBLE_EQ(report.latency.median, kSecond.gpuFinished - kOlderInput);
    EXPECT_DOUBLE_EQ(report.latency.max, kFirst.gpuFinished);
    EXPECT_DOUBLE_EQ(report.firstLatency.value_or(0.0), kFirst.gpuFinished);
    EXPECT_EQ(report.interval.count, 1U);
    EXPECT_DOUBLE_EQ(report.interval.max, kSecond.begin - kFirst.begin);
    EXPECT_DOUBLE_EQ(report.cpu.max, kFirst.end - kFirst.begin);
    EXPECT_DOUBLE_EQ(report.gpu.max, kFirst.gpuMilliseconds);
}

TEST(StrokeTimingTest, FrameWithoutInputHasNoLatency)
{
    constexpr FrameTimes kPainted{.begin = 1, .end = 2, .gpuFinished = 5, .gpuMilliseconds = 1.0};
    // カーソルだけが動いたフレーム
    constexpr FrameTimes kCursor{.begin = 17, .end = 18, .gpuFinished = 20, .gpuMilliseconds = 1.0};
    StrokeTiming timing;
    timing.addInput(at(0), 1);
    drawFrame(timing, 1, kPainted);
    drawFrame(timing, 2, kCursor);
    finishOnGpu(timing, 1, kPainted);
    finishOnGpu(timing, 2, kCursor);
    EXPECT_EQ(timing.report().latency.count, 1U);
    EXPECT_EQ(timing.report().gpu.count, 2U);
}

TEST(StrokeTimingTest, IgnoresFramesThatWereNotPresentedOrAreUnknown)
{
    StrokeTiming timing;
    timing.addInput(at(0), 1);
    timing.beginFrame(1, at(1));
    timing.endFrame(1, at(2), false);
    EXPECT_FALSE(timing.isWaitingForGpu());
    timing.addGpuResult(1, at(3), 1.0);
    timing.addGpuResult(2, at(3), 1.0); // 描き始めていない番号
    EXPECT_EQ(timing.report().cpu.count, 0U);
    EXPECT_EQ(timing.report().gpu.count, 0U);
}

TEST(StrokeTimingTest, DescribesMissingGpuResults)
{
    StrokeTiming timing;
    timing.addInput(at(0), 4);
    timing.beginFrame(1, at(1));
    timing.endFrame(1, at(3), true);
    const std::string text = describe(timing.report());
    EXPECT_EQ(text,
              "1 frames, 4 stamps; median/p95/max ms: latency n/a (first n/a), interval n/a, "
              "cpu 2.0/2.0/2.0, gpu n/a");
}
