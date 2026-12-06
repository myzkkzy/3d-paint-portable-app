#include "rhi/vulkan/Uploader.h"

#include "core/Log.h"
#include "rhi/vulkan/Buffer.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Texture.h"
#include "rhi/vulkan/Vma.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";
constexpr std::uint64_t kNoTimeout = std::numeric_limits<std::uint64_t>::max();

/// 転送元のバッファ（CPU から書ける。RAII）。転送が終わったらすぐ破棄する
class StagingBuffer
{
public:
    StagingBuffer(const Device& device, std::span<const std::byte> data)
        : m_allocator(device.allocator())
    {
        VkBufferCreateInfo buffer_info{};
        buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer_info.size = data.size();
        buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VmaAllocationCreateInfo alloc_info{};
        alloc_info.usage = VMA_MEMORY_USAGE_AUTO;
        alloc_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT
                           | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        m_result = vmaCreateBuffer(m_allocator,
                                   &buffer_info,
                                   &alloc_info,
                                   &m_buffer,
                                   &m_allocation,
                                   nullptr);
        if (m_result != VK_SUCCESS) {
            m_buffer = VK_NULL_HANDLE;
            m_allocation = nullptr;
            return;
        }
        device.setObjectName(VK_OBJECT_TYPE_BUFFER, m_buffer, "Staging buffer");
        // host coherent でないメモリのこともあるので、vmaCopyMemoryToAllocation で書いて flush する
        m_result = vmaCopyMemoryToAllocation(m_allocator, data.data(), m_allocation, 0, data.size());
    }

    ~StagingBuffer()
    {
        if (m_buffer != VK_NULL_HANDLE) {
            vmaDestroyBuffer(m_allocator, m_buffer, m_allocation);
        }
    }

    StagingBuffer(const StagingBuffer&) = delete;
    StagingBuffer& operator=(const StagingBuffer&) = delete;
    StagingBuffer(StagingBuffer&&) = delete;
    StagingBuffer& operator=(StagingBuffer&&) = delete;

    [[nodiscard]] VkBuffer handle() const noexcept { return m_buffer; }
    /// 作成と書き込みの結果
    [[nodiscard]] VkResult result() const noexcept { return m_result; }

private:
    VmaAllocator m_allocator = nullptr;
    VkBuffer m_buffer = VK_NULL_HANDLE;
    VmaAllocation m_allocation = nullptr;
    VkResult m_result = VK_SUCCESS;
};

/// 転送の結果を、この後に送るすべての処理（頂点の読み込み・シェーダーなど）から見えるようにする
void makeCopyVisible(VkCommandBuffer command_buffer)
{
    VkMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(command_buffer, &dependency);
}

void imageBarrier(VkCommandBuffer command_buffer, const VkImageMemoryBarrier2& barrier)
{
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(command_buffer, &dependency);
}

VkImageMemoryBarrier2 colorImageBarrier(VkImage image)
{
    VkImageMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS; // ミップマップの全段
    barrier.subresourceRange.layerCount = 1;
    return barrier;
}

} // namespace

std::optional<Uploader> Uploader::create(const Device& device)
{
    Uploader uploader;
    uploader.m_device = &device;
    const VkDevice handle = device.handle();

    VkCommandPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pool_info.queueFamilyIndex = device.queueFamily();
    VkResult result = vkCreateCommandPool(handle, &pool_info, nullptr, &uploader.m_commandPool);
    if (result != VK_SUCCESS) {
        uploader.m_commandPool = VK_NULL_HANDLE;
        log::error(kLogCategory,
                   "vkCreateCommandPool failed for the uploader (VkResult {})",
                   static_cast<int>(result));
        return std::nullopt;
    }
    device.setObjectName(VK_OBJECT_TYPE_COMMAND_POOL, uploader.m_commandPool, "Upload command pool");

    VkCommandBufferAllocateInfo command_info{};
    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    command_info.commandPool = uploader.m_commandPool;
    command_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command_info.commandBufferCount = 1;
    result = vkAllocateCommandBuffers(handle, &command_info, &uploader.m_commandBuffer);
    if (result != VK_SUCCESS) {
        uploader.m_commandBuffer = VK_NULL_HANDLE;
        log::error(kLogCategory,
                   "vkAllocateCommandBuffers failed for the uploader (VkResult {})",
                   static_cast<int>(result));
        return std::nullopt;
    }
    device.setObjectName(VK_OBJECT_TYPE_COMMAND_BUFFER,
                         uploader.m_commandBuffer,
                         "Upload command buffer");

    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    result = vkCreateFence(handle, &fence_info, nullptr, &uploader.m_fence);
    if (result != VK_SUCCESS) {
        uploader.m_fence = VK_NULL_HANDLE;
        log::error(kLogCategory,
                   "vkCreateFence failed for the uploader (VkResult {})",
                   static_cast<int>(result));
        return std::nullopt;
    }
    device.setObjectName(VK_OBJECT_TYPE_FENCE, uploader.m_fence, "Upload fence");
    return uploader;
}

Uploader::~Uploader()
{
    reset();
}

Uploader::Uploader(Uploader&& other) noexcept
    : m_device(std::exchange(other.m_device, nullptr))
    , m_commandPool(std::exchange(other.m_commandPool, VK_NULL_HANDLE))
    , m_commandBuffer(std::exchange(other.m_commandBuffer, VK_NULL_HANDLE))
    , m_fence(std::exchange(other.m_fence, VK_NULL_HANDLE))
{}

Uploader& Uploader::operator=(Uploader&& other) noexcept
{
    if (this != &other) {
        reset();
        m_device = std::exchange(other.m_device, nullptr);
        m_commandPool = std::exchange(other.m_commandPool, VK_NULL_HANDLE);
        m_commandBuffer = std::exchange(other.m_commandBuffer, VK_NULL_HANDLE);
        m_fence = std::exchange(other.m_fence, VK_NULL_HANDLE);
    }
    return *this;
}

void Uploader::reset() noexcept
{
    if (m_device == nullptr) {
        return;
    }
    // upload は完了を待ってから戻るので、GPU が使っているものは無い。
    // command buffer は pool と一緒に解放される
    const VkDevice handle = m_device->handle();
    if (m_fence != VK_NULL_HANDLE) {
        vkDestroyFence(handle, m_fence, nullptr);
        m_fence = VK_NULL_HANDLE;
    }
    if (m_commandPool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(handle, m_commandPool, nullptr);
        m_commandPool = VK_NULL_HANDLE;
        m_commandBuffer = VK_NULL_HANDLE;
    }
    m_device = nullptr;
}

template<class Record>
bool Uploader::submit(Record record)
{
    const VkDevice handle = m_device->handle();
    VkResult result = vkResetCommandPool(handle, m_commandPool, 0);
    if (result == VK_SUCCESS) {
        VkCommandBufferBeginInfo begin_info{};
        begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        result = vkBeginCommandBuffer(m_commandBuffer, &begin_info);
    }
    if (result == VK_SUCCESS) {
        record(m_commandBuffer);
        result = vkEndCommandBuffer(m_commandBuffer);
    }
    if (result == VK_SUCCESS) {
        result = vkResetFences(handle, 1, &m_fence);
    }
    if (result == VK_SUCCESS) {
        VkCommandBufferSubmitInfo command_info{};
        command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        command_info.commandBuffer = m_commandBuffer;
        VkSubmitInfo2 submit_info{};
        submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        submit_info.commandBufferInfoCount = 1;
        submit_info.pCommandBufferInfos = &command_info;
        result = vkQueueSubmit2(m_device->queue(), 1, &submit_info, m_fence);
    }
    if (result == VK_SUCCESS) {
        // 読み込み時だけの待ち（毎フレームの処理では待たない。ADR-023）
        result = vkWaitForFences(handle, 1, &m_fence, VK_TRUE, kNoTimeout);
    }
    if (result != VK_SUCCESS) {
        log::error(kLogCategory, "Upload failed (VkResult {})", static_cast<int>(result));
        return false;
    }
    return true;
}

bool Uploader::upload(const Buffer& dst, std::span<const std::byte> data, VkDeviceSize offset)
{
    if (data.empty() || offset > dst.size() || data.size() > dst.size() - offset) {
        log::error(kLogCategory,
                   "Upload to buffer {} is out of range ({} bytes at offset {}, buffer size {})",
                   dst.name(),
                   data.size(),
                   offset,
                   dst.size());
        return false;
    }

    if (dst.hostWritable()) {
        // CPU から直接書ける GPU のメモリ：ステージングを省く。書いた内容は次の送信から GPU に見える
        if (!dst.write(data, offset)) {
            return false; // 理由はログに出ている
        }
        log::trace(kLogCategory, "Uploaded {} bytes to {} directly", data.size(), dst.name());
        return true;
    }

    const StagingBuffer staging(*m_device, data);
    if (staging.result() != VK_SUCCESS) {
        log::error(kLogCategory,
                   "Failed to prepare a staging buffer for {} (VkResult {})",
                   dst.name(),
                   static_cast<int>(staging.result()));
        return false;
    }
    const bool done = submit([&](VkCommandBuffer command_buffer) {
        VkBufferCopy region{};
        region.dstOffset = offset;
        region.size = data.size();
        vkCmdCopyBuffer(command_buffer, staging.handle(), dst.handle(), 1, &region);
        makeCopyVisible(command_buffer);
    });
    if (done) {
        log::trace(kLogCategory, "Uploaded {} bytes to {} via staging", data.size(), dst.name());
    }
    return done;
}

bool Uploader::clear(const Texture& dst)
{
    return submit([&](VkCommandBuffer command_buffer) {
        VkImageMemoryBarrier2 to_transfer = colorImageBarrier(dst.handle());
        to_transfer.subresourceRange.aspectMask = dst.aspect();
        to_transfer.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        to_transfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        to_transfer.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
        to_transfer.srcAccessMask = VK_ACCESS_2_NONE;
        to_transfer.dstStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT;
        to_transfer.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        imageBarrier(command_buffer, to_transfer);

        const VkImageSubresourceRange range = to_transfer.subresourceRange;
        if (dst.aspect() == VK_IMAGE_ASPECT_DEPTH_BIT) {
            // 深度は 0（reverse-Z の一番遠い所。ADR-024）
            const VkClearDepthStencilValue farthest{.depth = 0.0F, .stencil = 0};
            vkCmdClearDepthStencilImage(command_buffer,
                                        dst.handle(),
                                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                        &farthest,
                                        1,
                                        &range);
        } else {
            const VkClearColorValue transparent_black{};
            vkCmdClearColorImage(command_buffer,
                                 dst.handle(),
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 &transparent_black,
                                 1,
                                 &range);
        }

        VkImageMemoryBarrier2 to_shader = colorImageBarrier(dst.handle());
        to_shader.subresourceRange.aspectMask = dst.aspect();
        to_shader.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        to_shader.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        to_shader.srcStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT;
        to_shader.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        to_shader.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        to_shader.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
        imageBarrier(command_buffer, to_shader);
    });
}

bool Uploader::upload(const Texture& dst, std::span<const std::byte> data)
{
    if (dst.aspect() != VK_IMAGE_ASPECT_COLOR_BIT) {
        log::error(kLogCategory, "Cannot upload to the depth texture {}", dst.name());
        return false;
    }
    if (data.size() != dst.byteSize()) {
        log::error(kLogCategory,
                   "Upload to texture {} has the wrong size ({} bytes, {} expected)",
                   dst.name(),
                   data.size(),
                   dst.byteSize());
        return false;
    }

    const StagingBuffer staging(*m_device, data);
    if (staging.result() != VK_SUCCESS) {
        log::error(kLogCategory,
                   "Failed to prepare a staging buffer for {} (VkResult {})",
                   dst.name(),
                   static_cast<int>(staging.result()));
        return false;
    }
    const bool done = submit([&](VkCommandBuffer command_buffer) {
        // 前の中身は捨てる（全体を書き換える）ので UNDEFINED から移す
        VkImageMemoryBarrier2 to_transfer = colorImageBarrier(dst.handle());
        to_transfer.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        to_transfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        to_transfer.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
        to_transfer.srcAccessMask = VK_ACCESS_2_NONE;
        to_transfer.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        to_transfer.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        imageBarrier(command_buffer, to_transfer);

        // 行の隙間なしに並べたデータを全体に写す
        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.layerCount = 1;
        region.imageExtent = VkExtent3D{.width = dst.width(), .height = dst.height(), .depth = 1};
        vkCmdCopyBufferToImage(command_buffer,
                               staging.handle(),
                               dst.handle(),
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               1,
                               &region);

        // シェーダーから読める layout に移し、この後に送るすべての処理から見えるようにする
        VkImageMemoryBarrier2 to_shader = colorImageBarrier(dst.handle());
        to_shader.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        to_shader.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        to_shader.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        to_shader.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        to_shader.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        to_shader.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
        imageBarrier(command_buffer, to_shader);
    });
    if (done) {
        log::trace(kLogCategory, "Uploaded {} bytes to {} via staging", data.size(), dst.name());
    }
    return done;
}

} // namespace ppa3d::rhi::vk
