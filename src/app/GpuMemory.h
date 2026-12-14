#pragma once

// GPU メモリの表示と、足りなくなりそうかの判定（#102、N-15、ADR-066）
//   MainWindow が 1 秒ごとに rhi::Device::memoryStatus を読み、ステータスバーに出す。
//   使える量（budget）の 90% を超えたら警告し、取り消しの履歴を捨てて 80% まで空けようとする

#include "rhi/Types.h"

#include <QString>

#include <cstdint>

namespace ppa3d::app {

/// 警告し、履歴を捨て始める使用量（budget に対する百分率）
inline constexpr std::uint64_t kGpuMemoryWarningPercent = 90;
/// 履歴を捨てて、ここまで空けようとする使用量（budget に対する百分率）
inline constexpr std::uint64_t kGpuMemoryTargetPercent = 80;

/// ステータスバーに出す文字列（例：「GPU memory 1.2 / 6.0 GB」）。budget が 0 なら使用量だけ
[[nodiscard]] QString gpuMemoryText(const rhi::GpuMemoryStatus& status);
/// ステータスバーのツールチップ（使用量・使える量・その取り方）
[[nodiscard]] QString gpuMemoryToolTip(const rhi::GpuMemoryStatus& status);
/// 使用量が budget の kGpuMemoryWarningPercent を超えているか（budget が 0 なら false）
[[nodiscard]] bool isGpuMemoryLow(const rhi::GpuMemoryStatus& status) noexcept;
/// 足りなくなりそうなら、kGpuMemoryTargetPercent まで下げるのに空ける大きさ（バイト）。そうでなければ 0
[[nodiscard]] std::uint64_t gpuMemoryToRelease(const rhi::GpuMemoryStatus& status) noexcept;

} // namespace ppa3d::app
