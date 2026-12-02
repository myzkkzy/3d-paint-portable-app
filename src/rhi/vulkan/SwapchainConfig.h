#pragma once

// swapchain の形式・枚数・大きさの選び方（#24）
//   GPU を使わずにテストできるよう、surface の問い合わせ結果から選ぶ処理だけをここに置く。

#include <volk.h>

#include <cstdint>
#include <optional>
#include <span>

namespace ppa3d::rhi::vk {

/// 表示に使う形式を選ぶ。sRGB の形式（B8G8R8A8_SRGB、R8G8B8A8_SRGB）を優先し（ADR-012）、
/// 無ければ最初の形式。formats が空なら nullopt
[[nodiscard]] std::optional<VkSurfaceFormatKHR> chooseSurfaceFormat(
    std::span<const VkSurfaceFormatKHR> formats) noexcept;

/// 書き込み時にリニアから sRGB に変換される形式か
[[nodiscard]] bool isSrgbFormat(VkFormat format) noexcept;

/// swapchain の画像の枚数。最小枚数 + 1（GPU の処理を待たずに次の画像を取れるように）。上限があれば超えない
[[nodiscard]] std::uint32_t chooseImageCount(const VkSurfaceCapabilitiesKHR& caps) noexcept;

/// swapchain の大きさ。surface が大きさを決めている（currentExtent が有効な）ならそれを使い、
/// 決めていなければ requested を surface の範囲に収める
[[nodiscard]] VkExtent2D chooseExtent(const VkSurfaceCapabilitiesKHR& caps,
                                      VkExtent2D requested) noexcept;

/// ウィンドウとの合成方法。不透明（OPAQUE）を優先し、無ければ対応している最初のもの
[[nodiscard]] VkCompositeAlphaFlagBitsKHR chooseCompositeAlpha(
    VkCompositeAlphaFlagsKHR supported) noexcept;

} // namespace ppa3d::rhi::vk
