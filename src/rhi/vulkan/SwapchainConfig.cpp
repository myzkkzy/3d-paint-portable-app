#include "rhi/vulkan/SwapchainConfig.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

namespace ppa3d::rhi::vk {

namespace {

/// 優先する形式（先頭ほど優先）。どれも sRGB の非線形の色空間で表示する
constexpr std::array<VkFormat, 2> kPreferredFormats{VK_FORMAT_B8G8R8A8_SRGB,
                                                    VK_FORMAT_R8G8B8A8_SRGB};

/// currentExtent がこの値なら、surface は大きさを決めていない（swapchain の大きさで決まる）
constexpr std::uint32_t kUndefinedExtent = std::numeric_limits<std::uint32_t>::max();

} // namespace

std::optional<VkSurfaceFormatKHR> chooseSurfaceFormat(
    std::span<const VkSurfaceFormatKHR> formats) noexcept
{
    if (formats.empty()) {
        return std::nullopt;
    }
    for (const VkFormat preferred : kPreferredFormats) {
        const auto found
            = std::ranges::find_if(formats, [preferred](const VkSurfaceFormatKHR& format) {
                  return format.format == preferred
                         && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
              });
        if (found != formats.end()) {
            return *found;
        }
    }
    return formats.front();
}

bool isSrgbFormat(VkFormat format) noexcept
{
    switch (format) {
    case VK_FORMAT_B8G8R8A8_SRGB:
    case VK_FORMAT_R8G8B8A8_SRGB:
    case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
        return true;
    default:
        return false;
    }
}

std::uint32_t chooseImageCount(const VkSurfaceCapabilitiesKHR& caps) noexcept
{
    std::uint32_t count = caps.minImageCount + 1;
    if (caps.maxImageCount > 0) { // 0 は上限なし
        count = std::min(count, caps.maxImageCount);
    }
    return count;
}

VkExtent2D chooseExtent(const VkSurfaceCapabilitiesKHR& caps, VkExtent2D requested) noexcept
{
    if (caps.currentExtent.width != kUndefinedExtent) {
        return caps.currentExtent;
    }
    return VkExtent2D{
        .width = std::clamp(requested.width, caps.minImageExtent.width, caps.maxImageExtent.width),
        .height = std::clamp(requested.height,
                             caps.minImageExtent.height,
                             caps.maxImageExtent.height),
    };
}

SurfaceExtentState checkSurfaceExtent(VkExtent2D swapchain_extent,
                                      const VkSurfaceCapabilitiesKHR& caps,
                                      VkExtent2D requested) noexcept
{
    const VkExtent2D extent = chooseExtent(caps, requested);
    if (extent.width == 0 || extent.height == 0) {
        return SurfaceExtentState::ZeroSize;
    }
    if (extent.width != swapchain_extent.width || extent.height != swapchain_extent.height) {
        return SurfaceExtentState::Changed;
    }
    return SurfaceExtentState::Unchanged;
}

VkCompositeAlphaFlagBitsKHR chooseCompositeAlpha(VkCompositeAlphaFlagsKHR supported) noexcept
{
    constexpr std::array<VkCompositeAlphaFlagBitsKHR, 4> kOrder{
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
        VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
    };
    for (const VkCompositeAlphaFlagBitsKHR alpha : kOrder) {
        if ((supported & alpha) != 0) {
            return alpha;
        }
    }
    return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR; // 仕様上、少なくとも 1 つは対応している
}

} // namespace ppa3d::rhi::vk
