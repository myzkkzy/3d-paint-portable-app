#pragma once

// 深度バッファの形式の選び方（#30、ADR-024）
//   GPU を使わずにテストできるよう、形式ごとの対応状況から選ぶ処理だけをここに置く。

#include <volk.h>

#include <array>
#include <functional>
#include <optional>

namespace ppa3d::rhi::vk {

/// 深度の形式の候補（優先する順）。reverse-Z では浮動小数点の D32_SFLOAT が最も精度がよい。
/// ステンシルは使わないので、ステンシル付きの形式は候補にしない
inline constexpr std::array<VkFormat, 3> kDepthFormatCandidates{
    VK_FORMAT_D32_SFLOAT,
    VK_FORMAT_X8_D24_UNORM_PACK32,
    VK_FORMAT_D16_UNORM,
};

/// 深度の形式に求める機能：深度の描画先にでき、シェーダーから読める（ペイントの遮蔽判定に使う。ADR-009）
inline constexpr VkFormatFeatureFlags kRequiredDepthFeatures
    = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;

/// 候補のうち、optimal_features（形式 → tiling が OPTIMAL のときの機能）が kRequiredDepthFeatures を
/// すべて持つ最初の形式。無ければ nullopt
[[nodiscard]] std::optional<VkFormat> chooseDepthFormat(
    const std::function<VkFormatFeatureFlags(VkFormat)>& optimal_features);

} // namespace ppa3d::rhi::vk
