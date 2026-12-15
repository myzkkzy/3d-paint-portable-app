#include "rhi/vulkan/GpuSelection.h"

#include "core/SpanAt.h"

namespace ppa3d::rhi::vk {

namespace {

// 優先度（大きいほど優先。0 は使えない）
constexpr int kPriorityUnsupported = 0;
constexpr int kPriorityLayered = 1; // Dozen など、別の API の上に実装したもの
constexpr int kPriorityOther = 2;   // CPU（ソフトウェア）など
constexpr int kPriorityVirtual = 3;
constexpr int kPriorityIntegrated = 4;
constexpr int kPriorityDiscrete = 5;

} // namespace

int gpuPriority(const GpuCandidate& candidate) noexcept
{
    if (!candidate.suitable()) {
        return kPriorityUnsupported;
    }
    // Dozen（Direct3D 12 の上に Vulkan を実装したもの）は、同じ GPU の本来のドライバより後にする
    if (candidate.driverId == VK_DRIVER_ID_MESA_DOZEN) {
        return kPriorityLayered;
    }
    switch (candidate.type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
        return kPriorityDiscrete;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
        return kPriorityIntegrated;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
        return kPriorityVirtual;
    default:
        return kPriorityOther;
    }
}

std::optional<std::size_t> chooseGpu(std::span<const GpuCandidate> candidates,
                                     std::optional<std::uint32_t> requested_index)
{
    if (requested_index) {
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            if (core::spanAt(candidates, i).index == *requested_index
                && core::spanAt(candidates, i).suitable()) {
                return i;
            }
        }
    }

    std::optional<std::size_t> best;
    int best_priority = kPriorityUnsupported;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const int priority = gpuPriority(core::spanAt(candidates, i));
        if (priority > best_priority
            || (priority > kPriorityUnsupported && priority == best_priority
                && core::spanAt(candidates, i).index < core::spanAt(candidates, *best).index)) {
            best = i;
            best_priority = priority;
        }
    }
    return best;
}

} // namespace ppa3d::rhi::vk
