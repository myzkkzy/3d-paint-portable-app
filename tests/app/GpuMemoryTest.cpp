// GPU メモリの表示と判定（#102、ADR-066）

#include "app/GpuMemory.h"
#include "rhi/Types.h"

#include <gtest/gtest.h>

#include <QString>

#include <cstdint>

namespace {

using ppa3d::app::gpuMemoryText;
using ppa3d::app::gpuMemoryToolTip;
using ppa3d::app::gpuMemoryToRelease;
using ppa3d::app::isGpuMemoryLow;
using ppa3d::rhi::GpuMemoryStatus;

constexpr std::uint64_t kGigabyte = std::uint64_t{1} << 30U;
constexpr std::uint64_t kMegabyte = std::uint64_t{1} << 20U;

GpuMemoryStatus status(std::uint64_t used, std::uint64_t budget)
{
    return GpuMemoryStatus{.usedBytes = used,
                           .budgetBytes = budget,
                           .budgetFromDriver = true,
                           .allocationFailures = 0};
}

} // namespace

TEST(GpuMemoryTest, ShowsTheUsageAndTheBudgetInGigabytes)
{
    constexpr std::uint64_t kUsed = (kGigabyte * 6) / 5; // 1.2 GB
    constexpr std::uint64_t kBudget = kGigabyte * 6;
    EXPECT_EQ(gpuMemoryText(status(kUsed, kBudget)), "GPU memory 1.2 / 6.0 GB");
    EXPECT_EQ(gpuMemoryText(status(kMegabyte * 100, 0)), "GPU memory 0.1 GB");
    EXPECT_TRUE(gpuMemoryToolTip(status(kUsed, kBudget)).contains("reported by the driver"));
    GpuMemoryStatus estimated = status(kUsed, kBudget);
    estimated.budgetFromDriver = false;
    EXPECT_TRUE(gpuMemoryToolTip(estimated).contains("estimated"));
}

TEST(GpuMemoryTest, IsLowAboveNinetyPercentOfTheBudget)
{
    constexpr std::uint64_t kBudget = kGigabyte * 10;
    EXPECT_FALSE(isGpuMemoryLow(status(kGigabyte * 9, kBudget))); // ちょうど 90% は警告しない
    EXPECT_TRUE(isGpuMemoryLow(status((kGigabyte * 9) + kMegabyte, kBudget)));
    EXPECT_FALSE(isGpuMemoryLow(status(kGigabyte * 9, 0))); // budget が分からなければ判定しない
}

TEST(GpuMemoryTest, ReleasesDownToEightyPercent)
{
    constexpr std::uint64_t kBudget = kGigabyte * 10;
    EXPECT_EQ(gpuMemoryToRelease(status(kGigabyte * 5, kBudget)), 0U);
    EXPECT_EQ(gpuMemoryToRelease(status(kGigabyte * 9, kBudget)), 0U);
    // 9.5 GB 使っていれば、8 GB まで 1.5 GB 空ける
    EXPECT_EQ(gpuMemoryToRelease(status((kGigabyte * 19) / 2, kBudget)), (kGigabyte * 3) / 2);
    // budget を超えていても同じ
    EXPECT_EQ(gpuMemoryToRelease(status(kGigabyte * 11, kBudget)), kGigabyte * 3);
}
