#pragma once

// GPU のバッファ（#29、ADR-023）
//   メモリは VMA で確保する。CPU から直接書ける GPU のメモリ（DEVICE_LOCAL かつ HOST_VISIBLE。
//   オンボード GPU や Resizable BAR）があればそれを選び、Uploader はステージングを省いて書き込む。

#include "rhi/vulkan/Vma.h"

#include <volk.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace ppa3d::rhi::vk {

class Device;

/// バッファのメモリの種類（ADR-023、ADR-025）
enum class BufferMemory : std::uint8_t {
    /// GPU のメモリ。CPU から直接書けるメモリ（DEVICE_LOCAL かつ HOST_VISIBLE）があればそれを選び、
    /// Uploader はステージングを省く。無ければステージングで送る（頂点・インデックスなど）
    Device,
    /// GPU だけが読むメモリ。いつもステージングで送る（ステージングの経路のテストにも使う）
    DeviceOnly,
    /// CPU からいつでも書けるメモリ（常に map しておく）。毎フレーム書き換える UBO など。
    /// Buffer::write で書く
    HostVisible,
    /// CPU 側のメモリ（HOST_VISIBLE を優先）。GPU が転送で書き読みし、CPU からは触らない（Undo のタイル。#89）
    HostStorage,
};

struct BufferDesc
{
    /// バイト数（0 は不可）
    VkDeviceSize size = 0;
    /// 使い道（VK_BUFFER_USAGE_VERTEX_BUFFER_BIT など）。転送先（TRANSFER_DST）は自動で足す
    VkBufferUsageFlags usage = 0;
    BufferMemory memory = BufferMemory::Device;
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

    /// CPU から直接書けるメモリに確保されたか（Uploader がステージングを省く。HostVisible ならいつも true）
    [[nodiscard]] bool hostWritable() const noexcept { return m_hostWritable; }

    /// data を offset バイト目から CPU で書き込む（hostWritable なバッファだけ）。
    /// GPU がこのバッファを使っている間に呼ばないこと。範囲外・書けないバッファは false（理由はログに出す）
    [[nodiscard]] bool write(std::span<const std::byte> data, VkDeviceSize offset = 0) const;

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
