#include "rhi/vulkan/TextureReadback.h"

#include "core/Log.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Texture.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string_view>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";
constexpr std::uint64_t kNoTimeout = std::numeric_limits<std::uint64_t>::max();

/// source の 0 段目を buffer に写し、source を元の layout（シェーダーから読める）に戻す
void recordCopy(VkCommandBuffer command_buffer, const Texture& source, VkBuffer buffer)
{
    VkImageMemoryBarrier2 image_barrier{};
    image_barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    image_barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    image_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    image_barrier.image = source.handle();
    image_barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    image_barrier.subresourceRange.levelCount = 1;
    image_barrier.subresourceRange.layerCount = 1;
    // 先に送った描画（同じ queue）の書き込みと読み込みが終わってから写す
    image_barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    image_barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    image_barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    image_barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    image_barrier.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    image_barrier.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
    VkDependencyInfo before{};
    before.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    before.imageMemoryBarrierCount = 1;
    before.pImageMemoryBarriers = &image_barrier;
    vkCmdPipelineBarrier2(command_buffer, &before);

    VkBufferImageCopy region{};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = VkExtent3D{.width = source.width(), .height = source.height(), .depth = 1};
    vkCmdCopyImageToBuffer(command_buffer,
                           source.handle(),
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           buffer,
                           1,
                           &region);

    image_barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    image_barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    image_barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    image_barrier.srcAccessMask = VK_ACCESS_2_NONE;
    image_barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    image_barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
    // バッファに書いた中身を CPU から見えるようにする
    VkMemoryBarrier2 host_barrier{};
    host_barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    host_barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    host_barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    host_barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    host_barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    VkDependencyInfo after = before;
    after.memoryBarrierCount = 1;
    after.pMemoryBarriers = &host_barrier;
    vkCmdPipelineBarrier2(command_buffer, &after);
}

} // namespace

std::unique_ptr<TextureReadback> TextureReadback::begin(const Device& device, const Texture& source)
{
    if (source.aspect() != VK_IMAGE_ASPECT_COLOR_BIT) {
        log::error(kLogCategory, "Cannot read back the depth texture {}", source.name());
        return nullptr;
    }
    auto readback = std::make_unique<TextureReadback>(Key{}, device);
    VkResult result = readback->createObjects(source.byteSize());
    if (result == VK_SUCCESS) {
        result = readback->submitCopy(source);
    }
    if (result != VK_SUCCESS) {
        log::error(kLogCategory,
                   "Cannot read back texture {} ({} bytes, VkResult {})",
                   source.name(),
                   source.byteSize(),
                   static_cast<int>(result));
        return nullptr;
    }
    return readback;
}

TextureReadback::~TextureReadback()
{
    const VkDevice handle = m_device->handle();
    if (m_submitted) {
        // 途中でやめたときだけ待つ。失敗（デバイスロストなど）しても破棄は続ける
        static_cast<void>(vkWaitForFences(handle, 1, &m_fence, VK_TRUE, kNoTimeout));
    }
    if (m_fence != VK_NULL_HANDLE) {
        vkDestroyFence(handle, m_fence, nullptr);
    }
    if (m_commandPool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(handle, m_commandPool, nullptr); // command buffer も一緒に解放される
    }
    if (m_buffer != VK_NULL_HANDLE) {
        vmaDestroyBuffer(m_device->allocator(), m_buffer, m_allocation);
    }
}

VkResult TextureReadback::createObjects(VkDeviceSize size)
{
    const VkDevice handle = m_device->handle();
    m_size = size;

    VkBufferCreateInfo buffer_info{};
    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer_info.size = size;
    buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo alloc_info{};
    alloc_info.usage = VMA_MEMORY_USAGE_AUTO;
    alloc_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT; // CPU で速く読めるメモリ
    VkResult result = vmaCreateBuffer(m_device->allocator(),
                                      &buffer_info,
                                      &alloc_info,
                                      &m_buffer,
                                      &m_allocation,
                                      nullptr);
    if (result != VK_SUCCESS) {
        m_buffer = VK_NULL_HANDLE;
        return result;
    }
    m_device->setObjectName(VK_OBJECT_TYPE_BUFFER, m_buffer, "Readback buffer");

    VkCommandPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pool_info.queueFamilyIndex = m_device->queueFamily();
    result = vkCreateCommandPool(handle, &pool_info, nullptr, &m_commandPool);
    if (result != VK_SUCCESS) {
        m_commandPool = VK_NULL_HANDLE;
        return result;
    }
    m_device->setObjectName(VK_OBJECT_TYPE_COMMAND_POOL, m_commandPool, "Readback command pool");

    VkCommandBufferAllocateInfo command_info{};
    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    command_info.commandPool = m_commandPool;
    command_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command_info.commandBufferCount = 1;
    result = vkAllocateCommandBuffers(handle, &command_info, &m_commandBuffer);
    if (result != VK_SUCCESS) {
        return result;
    }
    m_device->setObjectName(VK_OBJECT_TYPE_COMMAND_BUFFER,
                            m_commandBuffer,
                            "Readback command buffer");

    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    result = vkCreateFence(handle, &fence_info, nullptr, &m_fence);
    if (result != VK_SUCCESS) {
        m_fence = VK_NULL_HANDLE;
        return result;
    }
    m_device->setObjectName(VK_OBJECT_TYPE_FENCE, m_fence, "Readback fence");
    return VK_SUCCESS;
}

VkResult TextureReadback::submitCopy(const Texture& source)
{
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VkResult result = vkBeginCommandBuffer(m_commandBuffer, &begin_info);
    if (result != VK_SUCCESS) {
        return result;
    }
    recordCopy(m_commandBuffer, source, m_buffer);
    result = vkEndCommandBuffer(m_commandBuffer);
    if (result != VK_SUCCESS) {
        return result;
    }
    VkCommandBufferSubmitInfo command_info{};
    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    command_info.commandBuffer = m_commandBuffer;
    VkSubmitInfo2 submit_info{};
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit_info.commandBufferInfoCount = 1;
    submit_info.pCommandBufferInfos = &command_info;
    result = vkQueueSubmit2(m_device->queue(), 1, &submit_info, m_fence);
    m_submitted = result == VK_SUCCESS;
    return result;
}

ReadbackStatus TextureReadback::status() const
{
    const VkResult result = vkGetFenceStatus(m_device->handle(), m_fence);
    if (result == VK_SUCCESS) {
        return ReadbackStatus::Ready;
    }
    if (result == VK_NOT_READY) {
        return ReadbackStatus::Pending;
    }
    log::error(kLogCategory, "Texture readback failed (VkResult {})", static_cast<int>(result));
    return ReadbackStatus::Failed;
}

bool TextureReadback::copyTo(std::span<std::byte> out) const
{
    if (out.size() != m_size || status() != ReadbackStatus::Ready) {
        log::error(kLogCategory,
                   "Cannot copy the readback: not finished, or the wrong size ({} bytes, {} "
                   "expected)",
                   out.size(),
                   m_size);
        return false;
    }
    // host coherent でないメモリのこともあるので、vmaCopyAllocationToMemory で invalidate してから読む
    const VkResult result = vmaCopyAllocationToMemory(m_device->allocator(),
                                                      m_allocation,
                                                      0,
                                                      out.data(),
                                                      out.size());
    if (result != VK_SUCCESS) {
        log::error(kLogCategory,
                   "Cannot map the readback buffer (VkResult {})",
                   static_cast<int>(result));
        return false;
    }
    return true;
}

} // namespace ppa3d::rhi::vk
