#pragma once

// 使う GPU（物理デバイス）を選ぶ規則（#21、ADR-005）
//   Vulkan を呼ばない純粋な関数にして、GPU の無い環境でもテストできるようにしている。

#include <volk.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace ppa3d::rhi::vk {

/// GPU の候補。Device が vkEnumeratePhysicalDevices の結果から作る
struct GpuCandidate
{
    /// vkEnumeratePhysicalDevices での番号（--gpu で指定する番号）
    std::uint32_t index = 0;
    std::string name;
    VkPhysicalDeviceType type = VK_PHYSICAL_DEVICE_TYPE_OTHER;
    /// VkPhysicalDeviceDriverProperties::driverID（不明なら 0）
    VkDriverId driverId = {};
    /// 使えない理由（ログとエラー表示用の英語）。空なら必須の機能をすべて満たしている
    std::string unsupportedReason;

    [[nodiscard]] bool suitable() const noexcept { return unsupportedReason.empty(); }
};

/// 優先度（大きいほど優先）。使えない候補は 0
[[nodiscard]] int gpuPriority(const GpuCandidate& candidate) noexcept;

/// 使う候補の位置（candidates の添字）を返す。使える候補が無ければ nullopt。
///   requested_index（--gpu）があり、その番号の候補が使えるならそれを選ぶ。
///   それ以外は優先度が最も高いもの（外部 GPU → オンボード GPU → その他）。同じなら番号が小さいもの
[[nodiscard]] std::optional<std::size_t> chooseGpu(std::span<const GpuCandidate> candidates,
                                                   std::optional<std::uint32_t> requested_index);

} // namespace ppa3d::rhi::vk
