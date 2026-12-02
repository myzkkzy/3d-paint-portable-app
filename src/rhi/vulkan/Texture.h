#pragma once

// GPU のテクスチャ（2D、mip 1 段。#29、ADR-023）
//   メモリは VMA で確保する。並び（tiling）は OPTIMAL なので CPU から直接は書けず、
//   中身は Uploader がいつもステージングを通して送る。

#include "rhi/vulkan/Vma.h"

#include <volk.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace ppa3d::rhi::vk {

class Device;

struct TextureDesc
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    /// 色の形式。対応する形式は texelSize が 0 でないもの
    VkFormat format = VK_FORMAT_R8G8B8A8_SRGB;
    /// 使い道。転送先（TRANSFER_DST）は自動で足す
    VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT;
    /// デバッグ用の名前（debug utils とログ）
    std::string_view name;
};

/// 1 画素のバイト数。Texture が対応していない形式なら 0
[[nodiscard]] std::uint32_t texelSize(VkFormat format) noexcept;

/// VkImage・VMA の確保・VkImageView（RAII。ムーブだけできる）。Device より先に破棄すること。
/// 作った直後の layout は UNDEFINED。Uploader で送ると SHADER_READ_ONLY_OPTIMAL になる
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
    [[nodiscard]] VkImageView view() const noexcept { return m_view; }
    [[nodiscard]] VkFormat format() const noexcept { return m_format; }
    [[nodiscard]] std::uint32_t width() const noexcept { return m_width; }
    [[nodiscard]] std::uint32_t height() const noexcept { return m_height; }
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
    VkFormat m_format = VK_FORMAT_UNDEFINED;
    std::uint32_t m_width = 0;
    std::uint32_t m_height = 0;
    std::string m_name;
};

} // namespace ppa3d::rhi::vk
