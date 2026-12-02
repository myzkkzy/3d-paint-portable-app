// swapchain の形式・枚数・大きさの選び方（#24）。Vulkan を呼ばないので GPU の無い CI でも実行する

#include "rhi/vulkan/SwapchainConfig.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <vector>

namespace {

using ppa3d::rhi::vk::checkSurfaceExtent;
using ppa3d::rhi::vk::chooseCompositeAlpha;
using ppa3d::rhi::vk::chooseExtent;
using ppa3d::rhi::vk::chooseImageCount;
using ppa3d::rhi::vk::chooseSurfaceFormat;
using ppa3d::rhi::vk::isSrgbFormat;
using ppa3d::rhi::vk::SurfaceExtentState;

constexpr auto kSrgbNonlinear = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
constexpr std::uint32_t kUndefinedExtent = std::numeric_limits<std::uint32_t>::max();
constexpr std::uint32_t kWindowWidth = 800;
constexpr std::uint32_t kWindowHeight = 600;
constexpr std::uint32_t kMaxExtent = 4096;
constexpr std::uint32_t kTooWide = 8000;
constexpr std::uint32_t kRequestedHeight = 300;

VkSurfaceFormatKHR surfaceFormat(VkFormat format, VkColorSpaceKHR color_space = kSrgbNonlinear)
{
    return VkSurfaceFormatKHR{.format = format, .colorSpace = color_space};
}

/// 選ばれた形式（選べなければ VK_FORMAT_UNDEFINED）
VkFormat chosenFormat(const std::vector<VkSurfaceFormatKHR>& formats)
{
    return chooseSurfaceFormat(formats).value_or(surfaceFormat(VK_FORMAT_UNDEFINED)).format;
}

/// swapchain の画像の枚数の範囲（max が 0 なら上限なし）
struct ImageCounts
{
    std::uint32_t min = 0;
    std::uint32_t max = 0;
};

VkSurfaceCapabilitiesKHR caps(ImageCounts counts)
{
    VkSurfaceCapabilitiesKHR result{};
    result.minImageCount = counts.min;
    result.maxImageCount = counts.max;
    return result;
}

} // namespace

TEST(SwapchainConfigTest, PrefersSrgbFormat)
{
    const std::vector<VkSurfaceFormatKHR> formats{
        surfaceFormat(VK_FORMAT_B8G8R8A8_UNORM),
        surfaceFormat(VK_FORMAT_R8G8B8A8_SRGB),
        surfaceFormat(VK_FORMAT_B8G8R8A8_SRGB),
    };
    EXPECT_EQ(chosenFormat(formats), VK_FORMAT_B8G8R8A8_SRGB);
}

TEST(SwapchainConfigTest, FallsBackToRgbaSrgb)
{
    const std::vector<VkSurfaceFormatKHR> formats{
        surfaceFormat(VK_FORMAT_R8G8B8A8_UNORM),
        surfaceFormat(VK_FORMAT_R8G8B8A8_SRGB),
    };
    EXPECT_EQ(chosenFormat(formats), VK_FORMAT_R8G8B8A8_SRGB);
}

TEST(SwapchainConfigTest, IgnoresSrgbFormatInOtherColorSpace)
{
    const std::vector<VkSurfaceFormatKHR> formats{
        surfaceFormat(VK_FORMAT_A2B10G10R10_UNORM_PACK32),
        surfaceFormat(VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT),
    };
    // sRGB の非線形の色空間の sRGB 形式が無ければ、最初の形式
    EXPECT_EQ(chosenFormat(formats), VK_FORMAT_A2B10G10R10_UNORM_PACK32);
}

TEST(SwapchainConfigTest, NoFormatWhenEmpty)
{
    EXPECT_FALSE(chooseSurfaceFormat({}).has_value());
}

TEST(SwapchainConfigTest, KnowsSrgbFormats)
{
    EXPECT_TRUE(isSrgbFormat(VK_FORMAT_B8G8R8A8_SRGB));
    EXPECT_TRUE(isSrgbFormat(VK_FORMAT_R8G8B8A8_SRGB));
    EXPECT_FALSE(isSrgbFormat(VK_FORMAT_B8G8R8A8_UNORM));
}

TEST(SwapchainConfigTest, ImageCountIsMinimumPlusOne)
{
    EXPECT_EQ(chooseImageCount(caps({.min = 2, .max = 8})), 3U);
    EXPECT_EQ(chooseImageCount(caps({.min = 2, .max = 0})), 3U); // 0 は上限なし
    EXPECT_EQ(chooseImageCount(caps({.min = 3, .max = 3})), 3U); // 上限は超えない
}

TEST(SwapchainConfigTest, UsesCurrentExtentWhenDefined)
{
    VkSurfaceCapabilitiesKHR surface = caps({.min = 2, .max = 0});
    surface.currentExtent = {.width = kWindowWidth, .height = kWindowHeight};
    const VkExtent2D extent = chooseExtent(surface, {.width = 1, .height = 1});
    EXPECT_EQ(extent.width, kWindowWidth);
    EXPECT_EQ(extent.height, kWindowHeight);
}

TEST(SwapchainConfigTest, ClampsRequestedExtentWhenUndefined)
{
    VkSurfaceCapabilitiesKHR surface = caps({.min = 2, .max = 0});
    surface.currentExtent = {.width = kUndefinedExtent, .height = kUndefinedExtent};
    surface.minImageExtent = {.width = 1, .height = 1};
    surface.maxImageExtent = {.width = kMaxExtent, .height = kMaxExtent};
    const VkExtent2D extent = chooseExtent(surface, {.width = kTooWide, .height = kRequestedHeight});
    EXPECT_EQ(extent.width, kMaxExtent);
    EXPECT_EQ(extent.height, kRequestedHeight);
}

TEST(SwapchainConfigTest, SkipsWhenSurfaceExtentIsZero)
{
    // 最小化中は currentExtent が 0×0 になる。swapchain と要求の大きさが前のままでも描かない（#62）
    VkSurfaceCapabilitiesKHR surface = caps({.min = 2, .max = 0});
    surface.currentExtent = {.width = 0, .height = 0};
    const VkExtent2D window{.width = kWindowWidth, .height = kWindowHeight};
    EXPECT_EQ(checkSurfaceExtent(window, surface, window), SurfaceExtentState::ZeroSize);
}

TEST(SwapchainConfigTest, KeepsSwapchainWhileSurfaceExtentIsSame)
{
    VkSurfaceCapabilitiesKHR surface = caps({.min = 2, .max = 0});
    surface.currentExtent = {.width = kWindowWidth, .height = kWindowHeight};
    const VkExtent2D window{.width = kWindowWidth, .height = kWindowHeight};
    EXPECT_EQ(checkSurfaceExtent(window, surface, window), SurfaceExtentState::Unchanged);
}

TEST(SwapchainConfigTest, RecreatesWhenSurfaceExtentChanged)
{
    // 要求の大きさが前のままでも、surface の大きさが変わっていれば作り直す
    VkSurfaceCapabilitiesKHR surface = caps({.min = 2, .max = 0});
    surface.currentExtent = {.width = kWindowWidth, .height = kRequestedHeight};
    const VkExtent2D window{.width = kWindowWidth, .height = kWindowHeight};
    EXPECT_EQ(checkSurfaceExtent(window, surface, window), SurfaceExtentState::Changed);
    // swapchain がまだ無い（大きさ 0）ときも作る
    EXPECT_EQ(checkSurfaceExtent({}, surface, window), SurfaceExtentState::Changed);
}

TEST(SwapchainConfigTest, ComparesRequestedExtentWhenSurfaceExtentIsUndefined)
{
    VkSurfaceCapabilitiesKHR surface = caps({.min = 2, .max = 0});
    surface.currentExtent = {.width = kUndefinedExtent, .height = kUndefinedExtent};
    surface.minImageExtent = {.width = 1, .height = 1};
    surface.maxImageExtent = {.width = kMaxExtent, .height = kMaxExtent};
    const VkExtent2D window{.width = kWindowWidth, .height = kWindowHeight};
    EXPECT_EQ(checkSurfaceExtent(window, surface, window), SurfaceExtentState::Unchanged);
    EXPECT_EQ(checkSurfaceExtent(window,
                                 surface,
                                 {.width = kWindowWidth, .height = kRequestedHeight}),
              SurfaceExtentState::Changed);
}

TEST(SwapchainConfigTest, PrefersOpaqueCompositeAlpha)
{
    EXPECT_EQ(chooseCompositeAlpha(VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                                   | VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR),
              VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR);
    EXPECT_EQ(chooseCompositeAlpha(VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR),
              VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR);
}
