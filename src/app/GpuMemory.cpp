#include "app/GpuMemory.h"

#include "rhi/Types.h"

#include <QCoreApplication>
#include <QString>

#include <cstdint>

namespace ppa3d::app {

namespace {

/// 1 GB（Windows のタスクマネージャーと同じく 2 の 30 乗バイト）
constexpr std::uint64_t kPercent = 100;
constexpr double kBytesPerGigabyte = 1024.0 * 1024.0 * 1024.0;

/// GB で小数 1 桁
QString gigabytes(std::uint64_t bytes)
{
    return QString::number(static_cast<double>(bytes) / kBytesPerGigabyte, 'f', 1);
}

QString translate(const char* text)
{
    return QCoreApplication::translate("ppa3d::app::GpuMemory", text);
}

} // namespace

QString gpuMemoryText(const rhi::GpuMemoryStatus& status)
{
    if (status.budgetBytes == 0) {
        return translate("GPU memory %1 GB").arg(gigabytes(status.usedBytes));
    }
    return translate("GPU memory %1 / %2 GB")
        .arg(gigabytes(status.usedBytes), gigabytes(status.budgetBytes));
}

QString gpuMemoryToolTip(const rhi::GpuMemoryStatus& status)
{
    const QString source = status.budgetFromDriver ? translate("reported by the driver")
                                                   : translate("estimated from the memory size");
    return translate("GPU memory used by this application: %1 GB\n"
                     "Available to this application: %2 GB (%3)\n"
                     "When the usage passes %4% of the available memory, "
                     "the oldest undo steps are discarded to free memory.")
        .arg(gigabytes(status.usedBytes), gigabytes(status.budgetBytes), source)
        .arg(kGpuMemoryWarningPercent);
}

bool isGpuMemoryLow(const rhi::GpuMemoryStatus& status) noexcept
{
    // 100 倍しても、GPU のメモリの大きさでは桁あふれしない
    return status.budgetBytes > 0
           && status.usedBytes * kPercent > status.budgetBytes * kGpuMemoryWarningPercent;
}

std::uint64_t gpuMemoryToRelease(const rhi::GpuMemoryStatus& status) noexcept
{
    if (!isGpuMemoryLow(status)) {
        return 0;
    }
    const std::uint64_t target = status.budgetBytes * kGpuMemoryTargetPercent / kPercent;
    return status.usedBytes > target ? status.usedBytes - target : 0;
}

} // namespace ppa3d::app
