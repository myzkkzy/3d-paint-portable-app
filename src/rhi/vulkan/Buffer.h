#pragma once

// GPU のバッファ（#29、ADR-023）
//   メモリは VMA で確保する。CPU から直接書ける GPU のメモリ（DEVICE_LOCAL かつ HOST_VISIBLE。
//   オンボード GPU や Resizable BAR）があればそれを選び、Uploader はステージングを省いて書き込む。

#include "rhi/vulkan/Vma.h"

#include <volk.h>

#include <optional>
#include <string>
#include <string_view>

namespace ppa3d::rhi::vk {

class Device;

struct BufferDesc
{
    /// バイト数（0 は不可）
    VkDeviceSize size = 0;
    /// 使い道（VK_BUFFER_USAGE_VERTEX_BUFFER_BIT など）。転送先（TRANSFER_DST）は自動で足す
    VkBufferUsageFlags usage = 0;
    /// CPU から直接書けるメモリを選んでよいか。false ならいつもステージングを通して送る
    /// （GPU だけが読むメモリに置く。ステージングの経路のテストにも使う）
    bool allowHostWrite = true;
    /// デバッグ用の名前（debug utils とログ）
    std::string_view name;
};

/// VkBuffer と VMA の確保（RAII。ムーブだけできる）。Device より先に破棄すること。
/// 中身は Uploader で送る
class Buffer
{
public:
    /// 作れなければ std::nullopt（理由はログに出す。モデルの読み込み中に作るので例外にしない）
    [[nodiscard]] static std::optional<Buffer> create(const Device& device, const BufferDesc& desc);

    ~Buffer();

    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
    Buffer(Buffer&& other) noexcept;
    Buffer& operator=(Buffer&& other) noexcept;

    [[nodiscard]] VkBuffer handle() const noexcept { return m_buffer; }
    [[nodiscard]] VmaAllocation allocation() const noexcept { return m_allocation; }
    [[nodiscard]] VkDeviceSize size() const noexcept { return m_size; }
    [[nodiscard]] const std::string& name() const noexcept { return m_name; }

    /// CPU から直接書けるメモリに確保されたか（Uploader がステージングを省く）
    [[nodiscard]] bool hostWritable() const noexcept { return m_hostWritable; }

private:
    Buffer() = default;
    void reset() noexcept;

    VmaAllocator m_allocator = nullptr;
    VkBuffer m_buffer = VK_NULL_HANDLE;
    VmaAllocation m_allocation = nullptr;
    VkDeviceSize m_size = 0;
    bool m_hostWritable = false;
    std::string m_name;
};

} // namespace ppa3d::rhi::vk
