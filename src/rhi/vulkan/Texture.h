#pragma once

// GPU のテクスチャ（2D。#29、ADR-023。ミップマップは #81、ADR-043）
//   メモリは VMA で確保する。並び（tiling）は OPTIMAL なので CPU から直接は書けず、
//   中身は Uploader がいつもステージングを通して送る。

#include "rhi/vulkan/Vma.h"

#include <volk.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ppa3d::rhi::vk {

class Device;

struct TextureDesc
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    /// 形式。対応する形式は texelSize が 0 でないもの（色と、深度の D16・X8D24・D32。#82）
    VkFormat format = VK_FORMAT_R8G8B8A8_SRGB;
    /// 使い道。転送先（TRANSFER_DST）は自動で足す。ミップマップが 2 段以上なら転送元（TRANSFER_SRC）も足す
    VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT;
    /// ミップマップの段数（1 以上）。GPU がこの形式の縮小コピー（blit・リニア補間）に対応していなければ 1 段にする
    std::uint32_t mipLevels = 1;
    /// デバッグ用の名前（debug utils とログ）
    std::string_view name;
};

/// 1 画素のバイト数。Texture が対応していない形式なら 0
[[nodiscard]] std::uint32_t texelSize(VkFormat format) noexcept;

/// 深度の形式か（D16・X8D24・D32）
[[nodiscard]] bool isDepthFormat(VkFormat format) noexcept;

/// VkImage・VMA の確保・VkImageView（RAII。ムーブだけできる）。Device より先に破棄すること。
/// 作った直後の layout は UNDEFINED。Uploader で送るか塗りつぶすと、全段が SHADER_READ_ONLY_OPTIMAL になる
class Texture
{
public:
    /// 作れなければ std::nullopt（理由はログに出す。モデルの読み込み中に作るので例外にしない）
    [[nodiscard]] static std::optional<Texture> create(const Device& device,
                                                       const TextureDesc& desc);

    ~Texture();

    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;
    Texture(Texture&& other) noexcept;
    Texture& operator=(Texture&& other) noexcept;

    [[nodiscard]] VkImage handle() const noexcept { return m_image; }
    /// ミップマップの全段を見る view（シェーダーから読むとき）
    [[nodiscard]] VkImageView view() const noexcept { return m_view; }
    /// 段 level だけを見る view（描画先にするとき。ミップマップが 1 段なら view() と同じ）。
    /// 段の数以上の level なら VK_NULL_HANDLE
    [[nodiscard]] VkImageView attachmentView(std::uint32_t level = 0) const noexcept
    {
        if (m_levelViews.empty()) {
            return level == 0 ? m_view : VK_NULL_HANDLE;
        }
        return level < m_levelViews.size() ? m_levelViews.at(level) : VK_NULL_HANDLE;
    }
    [[nodiscard]] VkFormat format() const noexcept { return m_format; }
    [[nodiscard]] std::uint32_t width() const noexcept { return m_width; }
    [[nodiscard]] std::uint32_t height() const noexcept { return m_height; }
    [[nodiscard]] std::uint32_t mipLevels() const noexcept { return m_mipLevels; }
    /// 描画先にできるか（COLOR_ATTACHMENT で作ったか）
    [[nodiscard]] bool isColorTarget() const noexcept { return m_colorTarget; }
    /// 深度の描画先にできるか（DEPTH_STENCIL_ATTACHMENT で作ったか。#82）
    [[nodiscard]] bool isDepthTarget() const noexcept { return m_depthTarget; }
    /// 画像の面（色なら COLOR、深度の形式なら DEPTH）
    [[nodiscard]] VkImageAspectFlags aspect() const noexcept { return m_aspect; }
    [[nodiscard]] const std::string& name() const noexcept { return m_name; }

    /// 全体の中身のバイト数（width × height × texelSize）
    [[nodiscard]] VkDeviceSize byteSize() const noexcept;

private:
    Texture() = default;
    void reset() noexcept;

    VkDevice m_device = VK_NULL_HANDLE;
    VmaAllocator m_allocator = nullptr;
    VkImage m_image = VK_NULL_HANDLE;
    VmaAllocation m_allocation = nullptr;
    VkImageView m_view = VK_NULL_HANDLE;
    /// 段ごとの view（描画先にできて、ミップマップが 2 段以上のときだけ作る。#107 で全段に描けるようにした）
    std::vector<VkImageView> m_levelViews;
    VkFormat m_format = VK_FORMAT_UNDEFINED;
    std::uint32_t m_width = 0;
    std::uint32_t m_height = 0;
    std::uint32_t m_mipLevels = 1;
    bool m_colorTarget = false;
    bool m_depthTarget = false;
    VkImageAspectFlags m_aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    std::string m_name;
};

} // namespace ppa3d::rhi::vk
