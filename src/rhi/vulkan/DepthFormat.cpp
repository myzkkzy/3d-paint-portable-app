#include "rhi/vulkan/DepthFormat.h"

#include <functional>
#include <optional>

namespace ppa3d::rhi::vk {

std::optional<VkFormat> chooseDepthFormat(
    const std::function<VkFormatFeatureFlags(VkFormat)>& optimal_features)
{
    for (const VkFormat format : kDepthFormatCandidates) {
        if ((optimal_features(format) & kRequiredDepthFeatures) == kRequiredDepthFeatures) {
            return format;
        }
    }
    return std::nullopt;
}

} // namespace ppa3d::rhi::vk
