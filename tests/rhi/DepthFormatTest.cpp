// 深度の形式の選び方（#30、ADR-024）。Vulkan を呼ばないので GPU の無い CI でも実行する

#include "rhi/vulkan/DepthFormat.h"

#include <gtest/gtest.h>

#include <map>
#include <optional>

namespace {

using ppa3d::rhi::vk::chooseDepthFormat;
using ppa3d::rhi::vk::kRequiredDepthFeatures;

/// 形式ごとの機能を表で渡す（表に無い形式は何もできない）
std::optional<VkFormat> choose(const std::map<VkFormat, VkFormatFeatureFlags>& features)
{
    return chooseDepthFormat([&features](VkFormat format) -> VkFormatFeatureFlags {
        const auto found = features.find(format);
        return found == features.end() ? 0 : found->second;
    });
}

} // namespace

TEST(DepthFormatTest, PrefersFloatingPointDepth)
{
    EXPECT_EQ(choose({{VK_FORMAT_D16_UNORM, kRequiredDepthFeatures},
                      {VK_FORMAT_X8_D24_UNORM_PACK32, kRequiredDepthFeatures},
                      {VK_FORMAT_D32_SFLOAT, kRequiredDepthFeatures}}),
              VK_FORMAT_D32_SFLOAT);
}

TEST(DepthFormatTest, FallsBackInOrder)
{
    EXPECT_EQ(choose({{VK_FORMAT_D16_UNORM, kRequiredDepthFeatures},
                      {VK_FORMAT_X8_D24_UNORM_PACK32, kRequiredDepthFeatures}}),
              VK_FORMAT_X8_D24_UNORM_PACK32);
    EXPECT_EQ(choose({{VK_FORMAT_D16_UNORM, kRequiredDepthFeatures}}), VK_FORMAT_D16_UNORM);
}

TEST(DepthFormatTest, RequiresBothAttachmentAndSampling)
{
    // D32_SFLOAT は描画先にできるが、シェーダーから読めない（ペイントの遮蔽判定に使えない）
    EXPECT_EQ(choose({{VK_FORMAT_D32_SFLOAT, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT},
                      {VK_FORMAT_D16_UNORM, kRequiredDepthFeatures}}),
              VK_FORMAT_D16_UNORM);
    EXPECT_EQ(choose({{VK_FORMAT_D32_SFLOAT, VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT}}), std::nullopt);
}

TEST(DepthFormatTest, IgnoresStencilFormats)
{
    // ステンシルは使わないので、ステンシル付きの形式しか無ければ選ばない
    EXPECT_EQ(choose({{VK_FORMAT_D24_UNORM_S8_UINT, kRequiredDepthFeatures},
                      {VK_FORMAT_D32_SFLOAT_S8_UINT, kRequiredDepthFeatures}}),
              std::nullopt);
}
