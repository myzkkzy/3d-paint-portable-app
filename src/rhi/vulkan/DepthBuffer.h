#pragma once

// 深度バッファ（#30、ADR-024）
//   描画先（swapchain やオフスクリーンの画像）と同じ大きさで作り、大きさが変わったら作り直す。
//   reverse-Z で使う（手前が 1、奥が 0。0 でクリアし、GREATER で比べる）。

#include "rhi/vulkan/Vma.h"

#include <volk.h>

#include <cstdint>
#include <optional>
#include <string_view>

namespace ppa3d::rhi::vk {

class Device;

/// reverse-Z の深度のクリア値（いちばん奥）
inline constexpr float kDepthClearValue = 0.0F;

struct DepthBufferDesc
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    /// 深度の形式（Device::depthFormat()）
    VkFormat format = VK_FORMAT_UNDEFINED;
    /// デバッグ用の名前（debug utils とログ）
    std::string_view name;
};

/// 深度の VkImage・VMA の確保・VkImageView（RAII。ムーブだけできる）。Device より先に破棄すること。
/// 作った直後の layout は UNDEFINED。使う側が毎回 DEPTH_ATTACHMENT_OPTIMAL に移してクリアする
class DepthBuffer
{
public:
    /// 作れなければ std::nullopt（理由はログに出す。リサイズ中に作り直すので例外にしない）
    [[nodiscard]] static std::optional<DepthBuffer> create(const Device& device,
                                                           const DepthBufferDesc& desc);

    ~DepthBuffer();

    DepthBuffer(const DepthBuffer&) = delete;
    DepthBuffer& operator=(const DepthBuffer&) = delete;
    DepthBuffer(DepthBuffer&& other) noexcept;
    DepthBuffer& operator=(DepthBuffer&& other) noexcept;

    [[nodiscard]] VkImage handle() const noexcept { return m_image; }
    [[nodiscard]] VkImageView view() const noexcept { return m_view; }
    [[nodiscard]] VkFormat format() const noexcept { return m_format; }

private:
    DepthBuffer() = default;
    void reset() noexcept;

    VkDevice m_device = VK_NULL_HANDLE;
    VmaAllocator m_allocator = nullptr;
    VkImage m_image = VK_NULL_HANDLE;
    VmaAllocation m_allocation = nullptr;
    VkImageView m_view = VK_NULL_HANDLE;
    VkFormat m_format = VK_FORMAT_UNDEFINED;
};

/// 深度バッファを描画の前に DEPTH_ATTACHMENT_OPTIMAL に移すバリア（前の中身は捨てる）。
/// 1 枚を複数のフレームで使い回すので、前に送ったフレームの深度の読み書きが終わるのを待つ
[[nodiscard]] VkImageMemoryBarrier2 depthAttachmentBarrier(VkImage image) noexcept;

/// dynamic rendering の深度の描画先（kDepthClearValue でクリアし、描き終わったら捨てる）
[[nodiscard]] VkRenderingAttachmentInfo depthAttachmentInfo(VkImageView view) noexcept;

} // namespace ppa3d::rhi::vk
