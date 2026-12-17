#include "render/OffscreenRenderer.h"

#include "rhi/FrameRecorder.h"
#include "rhi/vulkan/CommandList.h"
#include "rhi/vulkan/Convert.h"
#include "rhi/vulkan/Device.h"

#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>

namespace ppa3d::test {

namespace {

constexpr std::uint32_t kBytesPerPixel = 4;
constexpr std::uint64_t kNoTimeout = std::numeric_limits<std::uint64_t>::max();

/// 失敗したら、どの関数かを添えて std::runtime_error を投げる
void check(VkResult result, std::string_view what)
{
    if (result != VK_SUCCESS) {
        throw std::runtime_error(
            std::format("{} failed (VkResult {})", what, static_cast<int>(result)));
    }
}

VkImageMemoryBarrier2 colorImageBarrier(VkImage image)
{
    VkImageMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.layerCount = 1;
    return barrier;
}

void pipelineBarrier(VkCommandBuffer command_buffer, const VkImageMemoryBarrier2& barrier)
{
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(command_buffer, &dependency);
}

} // namespace

OffscreenRenderer::OffscreenRenderer(const rhi::vk::Device& device, const OffscreenDesc& desc)
    : m_device(&device)
    , m_desc(desc)
{
    if (desc.width == 0 || desc.height == 0) {
        throw std::runtime_error("Offscreen target size must not be zero");
    }
    try {
        const VkDevice handle = device.handle();

        // 描画先の画像（GPU のメモリ）。描いた後にバッファへ写すので TRANSFER_SRC も付ける
        VkImageCreateInfo image_info{};
        image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        image_info.imageType = VK_IMAGE_TYPE_2D;
        image_info.format = desc.format;
        image_info.extent = VkExtent3D{.width = desc.width, .height = desc.height, .depth = 1};
        image_info.mipLevels = 1;
        image_info.arrayLayers = 1;
        image_info.samples = VK_SAMPLE_COUNT_1_BIT;
        image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
        image_info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VmaAllocationCreateInfo image_alloc{};
        image_alloc.usage = VMA_MEMORY_USAGE_AUTO;
        check(vmaCreateImage(device.allocator(),
                             &image_info,
                             &image_alloc,
                             &m_image,
                             &m_imageAllocation,
                             nullptr),
              "vmaCreateImage");
        device.setObjectName(VK_OBJECT_TYPE_IMAGE, m_image, "Offscreen color image");

        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = m_image;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = desc.format;
        view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        view_info.subresourceRange.levelCount = 1;
        view_info.subresourceRange.layerCount = 1;
        check(vkCreateImageView(handle, &view_info, nullptr, &m_imageView), "vkCreateImageView");
        device.setObjectName(VK_OBJECT_TYPE_IMAGE_VIEW, m_imageView, "Offscreen color image view");

        m_depth = rhi::vk::DepthBuffer::create(
            device,
            rhi::vk::DepthBufferDesc{.width = desc.width,
                                     .height = desc.height,
                                     .format = device.depthFormat(),
                                     .name = "Offscreen depth buffer"});
        if (!m_depth) {
            throw std::runtime_error("DepthBuffer::create failed");
        }

        // 読み戻し先のバッファ（CPU から読める。常に map しておく）
        VkBufferCreateInfo buffer_info{};
        buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer_info.size = static_cast<VkDeviceSize>(desc.width) * desc.height * kBytesPerPixel;
        buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VmaAllocationCreateInfo buffer_alloc{};
        buffer_alloc.usage = VMA_MEMORY_USAGE_AUTO;
        buffer_alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
                             | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        check(vmaCreateBuffer(device.allocator(),
                              &buffer_info,
                              &buffer_alloc,
                              &m_buffer,
                              &m_bufferAllocation,
                              nullptr),
              "vmaCreateBuffer");
        device.setObjectName(VK_OBJECT_TYPE_BUFFER, m_buffer, "Offscreen readback buffer");

        VkCommandPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool_info.queueFamilyIndex = device.queueFamily();
        check(vkCreateCommandPool(handle, &pool_info, nullptr, &m_commandPool),
              "vkCreateCommandPool");
        device.setObjectName(VK_OBJECT_TYPE_COMMAND_POOL, m_commandPool, "Offscreen command pool");

        VkCommandBufferAllocateInfo command_info{};
        command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        command_info.commandPool = m_commandPool;
        command_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        command_info.commandBufferCount = 1;
        check(vkAllocateCommandBuffers(handle, &command_info, &m_commandBuffer),
              "vkAllocateCommandBuffers");
        device.setObjectName(VK_OBJECT_TYPE_COMMAND_BUFFER,
                             m_commandBuffer,
                             "Offscreen command buffer");

        VkFenceCreateInfo fence_info{};
        fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        check(vkCreateFence(handle, &fence_info, nullptr, &m_fence), "vkCreateFence");
        device.setObjectName(VK_OBJECT_TYPE_FENCE, m_fence, "Offscreen fence");
    } catch (...) {
        destroy();
        throw;
    }
}

OffscreenRenderer::~OffscreenRenderer()
{
    destroy();
}

void OffscreenRenderer::destroy() noexcept
{
    const VkDevice handle = m_device->handle();
    if (m_commandPool != VK_NULL_HANDLE) {
        // 送った処理が残っていれば終わるまで待つ（render は待ってから戻るので、通常はすぐ戻る）。
        // fence は送る前に unsignaled にするので、送信に失敗したときに待ち続けないよう queue で待つ
        vkQueueWaitIdle(m_device->queue());
    }
    // 作った順と逆に破棄する。command buffer は pool と一緒に解放される
    if (m_fence != VK_NULL_HANDLE) {
        vkDestroyFence(handle, m_fence, nullptr);
        m_fence = VK_NULL_HANDLE;
    }
    if (m_commandPool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(handle, m_commandPool, nullptr);
        m_commandPool = VK_NULL_HANDLE;
        m_commandBuffer = VK_NULL_HANDLE;
    }
    if (m_buffer != VK_NULL_HANDLE) {
        vmaDestroyBuffer(m_device->allocator(), m_buffer, m_bufferAllocation);
        m_buffer = VK_NULL_HANDLE;
        m_bufferAllocation = nullptr;
    }
    m_depth.reset();
    if (m_imageView != VK_NULL_HANDLE) {
        vkDestroyImageView(handle, m_imageView, nullptr);
        m_imageView = VK_NULL_HANDLE;
    }
    if (m_image != VK_NULL_HANDLE) {
        vmaDestroyImage(m_device->allocator(), m_image, m_imageAllocation);
        m_image = VK_NULL_HANDLE;
        m_imageAllocation = nullptr;
    }
}

Image OffscreenRenderer::render(rhi::FrameRecorder& recorder,
                                const rhi::Color& clear_color,
                                const core::Camera& camera,
                                const std::optional<core::BrushCursor>& brush_cursor,
                                const std::optional<core::StrokeFrame>& stroke,
                                const std::optional<core::Channel>& display_channel,
                                float environment_rotation)
{
    if (!m_depth) {
        throw std::runtime_error("The offscreen target has no depth buffer");
    }
    if (!recorder.prepare(
            rhi::RenderTargetFormats{.color = rhi::vk::fromVkFormat(m_desc.format),
                                     .depth = rhi::vk::fromVkFormat(m_depth->format())})) {
        throw std::runtime_error("FrameRecorder::prepare failed");
    }
    const VkDevice handle = m_device->handle();
    check(vkResetCommandPool(handle, m_commandPool, 0), "vkResetCommandPool");
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(m_commandBuffer, &begin_info), "vkBeginCommandBuffer");
    record(recorder,
           clear_color,
           camera,
           brush_cursor,
           stroke,
           display_channel,
           environment_rotation);
    check(vkEndCommandBuffer(m_commandBuffer), "vkEndCommandBuffer");

    VkCommandBufferSubmitInfo command_info{};
    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    command_info.commandBuffer = m_commandBuffer;
    VkSubmitInfo2 submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &command_info;
    check(vkResetFences(handle, 1, &m_fence), "vkResetFences");
    check(vkQueueSubmit2(m_device->queue(), 1, &submit, m_fence), "vkQueueSubmit2");
    // テスト専用の同期の読み戻し：GPU の完了を待つ
    check(vkWaitForFences(handle, 1, &m_fence, VK_TRUE, kNoTimeout), "vkWaitForFences");

    // host coherent でないメモリのこともあるので、読む前に CPU 側のキャッシュを無効にする
    check(vmaInvalidateAllocation(m_device->allocator(), m_bufferAllocation, 0, VK_WHOLE_SIZE),
          "vmaInvalidateAllocation");
    VmaAllocationInfo info{};
    vmaGetAllocationInfo(m_device->allocator(), m_bufferAllocation, &info);
    if (info.pMappedData == nullptr) {
        throw std::runtime_error("The readback buffer is not mapped");
    }

    Image image;
    image.width = m_desc.width;
    image.height = m_desc.height;
    const std::span<const std::uint8_t> bytes(static_cast<const std::uint8_t*>(info.pMappedData),
                                              image.pixelCount() * kBytesPerPixel);
    image.rgba.assign(bytes.begin(), bytes.end());
    return image;
}

void OffscreenRenderer::record(rhi::FrameRecorder& recorder,
                               const rhi::Color& clear_color,
                               const core::Camera& camera,
                               const std::optional<core::BrushCursor>& brush_cursor,
                               const std::optional<core::StrokeFrame>& stroke,
                               const std::optional<core::Channel>& display_channel,
                               float environment_rotation) const
{
    const VkExtent2D extent{.width = m_desc.width, .height = m_desc.height};
    // 1 フレームずつ描いて完了を待つので、いつもフレーム 0 を使う
    const rhi::FrameContext context{.extent = rhi::Extent2D{.width = extent.width,
                                                            .height = extent.height},
                                    .frameIndex = 0,
                                    .camera = camera,
                                    .brushCursor = brush_cursor,
                                    .stroke = stroke,
                                    .displayChannel = display_channel,
                                    .environmentRotation = environment_rotation};
    rhi::vk::CommandList commands(*m_device, m_commandBuffer);
    // 画面に描く前に、テクスチャへの描画（ペイントの合成など。#81）を記録する
    recorder.recordOffscreen(commands, context);

    // 前の内容は要らない（全体をクリアする）ので UNDEFINED から移す
    VkImageMemoryBarrier2 to_attachment = colorImageBarrier(m_image);
    to_attachment.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    to_attachment.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    to_attachment.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
    to_attachment.srcAccessMask = VK_ACCESS_2_NONE;
    to_attachment.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    to_attachment.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    pipelineBarrier(m_commandBuffer, to_attachment);
    // 深度バッファはコンストラクタで作るので、描くときには必ずある
    if (m_depth) {
        pipelineBarrier(m_commandBuffer, rhi::vk::depthAttachmentBarrier(m_depth->handle()));
    }

    VkRenderingAttachmentInfo attachment{};
    attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    attachment.imageView = m_imageView;
    attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    // 色はリニアで渡す。sRGB の形式なので書き込み時に sRGB に変換される（ADR-012）
    attachment.clearValue.color.float32[0] = clear_color.r;
    attachment.clearValue.color.float32[1] = clear_color.g;
    attachment.clearValue.color.float32[2] = clear_color.b;
    attachment.clearValue.color.float32[3] = clear_color.a;

    VkRenderingInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea.extent = extent;
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &attachment;
    VkRenderingAttachmentInfo depth_attachment{};
    if (m_depth) {
        depth_attachment = rhi::vk::depthAttachmentInfo(m_depth->view());
        rendering.pDepthAttachment = &depth_attachment;
    }
    vkCmdBeginRendering(m_commandBuffer, &rendering);
    recorder.record(commands, context);
    vkCmdEndRendering(m_commandBuffer);

    // 描き終わってから、バッファへ写せる layout に移す
    VkImageMemoryBarrier2 to_transfer = colorImageBarrier(m_image);
    to_transfer.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    to_transfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    to_transfer.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    to_transfer.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    to_transfer.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    to_transfer.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
    pipelineBarrier(m_commandBuffer, to_transfer);

    // 隙間なく並べて写す（1 行 = width 画素）
    VkBufferImageCopy region{};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = VkExtent3D{.width = m_desc.width, .height = m_desc.height, .depth = 1};
    vkCmdCopyImageToBuffer(m_commandBuffer,
                           m_image,
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           m_buffer,
                           1,
                           &region);

    // 写し終わった内容を CPU から読めるようにする（fence を待った後に読む）
    VkMemoryBarrier2 to_host{};
    to_host.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    to_host.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    to_host.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    to_host.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    to_host.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &to_host;
    vkCmdPipelineBarrier2(m_commandBuffer, &dependency);
}

} // namespace ppa3d::test
