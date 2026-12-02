#include "rhi/vulkan/Buffer.h"

#include "core/Log.h"
#include "rhi/vulkan/Device.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

} // namespace

std::optional<Buffer> Buffer::create(const Device& device, const BufferDesc& desc)
{
    if (desc.size == 0) {
        log::error(kLogCategory, "Buffer {} has no size", desc.name);
        return std::nullopt;
    }

    VkBufferCreateInfo buffer_info{};
    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer_info.size = desc.size;
    buffer_info.usage = desc.usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo alloc_info{};
    if (desc.allowHostWrite) {
        // CPU から順に書くだけのメモリ。DEVICE_LOCAL かつ HOST_VISIBLE があれば VMA がそれを選び、
        // 無ければ（外部 GPU で Resizable BAR が無効など）GPU だけが読むメモリにして、ステージングで送る
        alloc_info.usage = VMA_MEMORY_USAGE_AUTO;
        alloc_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT
                           | VMA_ALLOCATION_CREATE_HOST_ACCESS_ALLOW_TRANSFER_INSTEAD_BIT
                           | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    } else {
        alloc_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    }

    Buffer buffer;
    buffer.m_allocator = device.allocator();
    buffer.m_size = desc.size;
    buffer.m_name = desc.name;
    const VkResult result = vmaCreateBuffer(device.allocator(),
                                            &buffer_info,
                                            &alloc_info,
                                            &buffer.m_buffer,
                                            &buffer.m_allocation,
                                            nullptr);
    if (result != VK_SUCCESS) {
        buffer.m_buffer = VK_NULL_HANDLE;
        buffer.m_allocation = nullptr;
        log::error(kLogCategory,
                   "Failed to create buffer {} ({} bytes, VkResult {})",
                   desc.name,
                   desc.size,
                   static_cast<int>(result));
        return std::nullopt;
    }

    VkMemoryPropertyFlags properties = 0;
    vmaGetAllocationMemoryProperties(device.allocator(), buffer.m_allocation, &properties);
    buffer.m_hostWritable = desc.allowHostWrite
                            && (properties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;

    device.setObjectName(VK_OBJECT_TYPE_BUFFER, buffer.m_buffer, desc.name);
    log::debug(kLogCategory,
               "Buffer created: {} ({} bytes, {})",
               desc.name,
               desc.size,
               buffer.m_hostWritable ? "host-writable" : "device-only");
    return buffer;
}

Buffer::~Buffer()
{
    reset();
}

Buffer::Buffer(Buffer&& other) noexcept
    : m_allocator(std::exchange(other.m_allocator, nullptr))
    , m_buffer(std::exchange(other.m_buffer, VK_NULL_HANDLE))
    , m_allocation(std::exchange(other.m_allocation, nullptr))
    , m_size(std::exchange(other.m_size, 0))
    , m_hostWritable(std::exchange(other.m_hostWritable, false))
    , m_name(std::move(other.m_name))
{}

Buffer& Buffer::operator=(Buffer&& other) noexcept
{
    if (this != &other) {
        reset();
        m_allocator = std::exchange(other.m_allocator, nullptr);
        m_buffer = std::exchange(other.m_buffer, VK_NULL_HANDLE);
        m_allocation = std::exchange(other.m_allocation, nullptr);
        m_size = std::exchange(other.m_size, 0);
        m_hostWritable = std::exchange(other.m_hostWritable, false);
        m_name = std::move(other.m_name);
    }
    return *this;
}

void Buffer::reset() noexcept
{
    if (m_buffer != VK_NULL_HANDLE) {
        vmaDestroyBuffer(m_allocator, m_buffer, m_allocation);
        m_buffer = VK_NULL_HANDLE;
        m_allocation = nullptr;
    }
}

} // namespace ppa3d::rhi::vk
