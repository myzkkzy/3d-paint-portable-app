#include "rhi/vulkan/DepthBuffer.h"

#include "core/Log.h"
#include "rhi/vulkan/Device.h"

#include <format>
#include <optional>
#include <string_view>
#include <utility>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

/// 深度の読み書きをする段階（深度テストは断片シェーダーの前後で行われる）
constexpr VkPipelineStageFlags2 kDepthStages = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
                                               | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;

} // namespace

std::optional<DepthBuffer> DepthBuffer::create(const Device& device, const DepthBufferDesc& desc)
{
    if (desc.width == 0 || desc.height == 0 || desc.format == VK_FORMAT_UNDEFINED) {
        log::error(kLogCategory, "Depth buffer {} has no size or format", desc.name);
        return std::nullopt;
    }

    VkImageCreateInfo image_info{};
    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = desc.format;
    image_info.extent = VkExtent3D{.width = desc.width, .height = desc.height, .depth = 1};
    image_info.mipLevels = 1;
    image_info.arrayLayers = 1;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    // シェーダーから読む（ペイントの遮蔽判定。ADR-009）ときは SAMPLED を足す。形式はそれも選べるものにしてある
    image_info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    // 描画先は専用のメモリにする（VMA の推奨。大きく、リサイズで作り直すため）
    VmaAllocationCreateInfo alloc_info{};
    alloc_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    alloc_info.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;

    DepthBuffer depth;
    depth.m_device = device.handle();
    depth.m_allocator = device.allocator();
    depth.m_format = desc.format;

    VkResult result = vmaCreateImage(device.allocator(),
                                     &image_info,
                                     &alloc_info,
                                     &depth.m_image,
                                     &depth.m_allocation,
                                     nullptr);
    if (result != VK_SUCCESS) {
        depth.m_image = VK_NULL_HANDLE;
        depth.m_allocation = nullptr;
        log::error(kLogCategory,
                   "Failed to create depth buffer {} ({}x{}, VkResult {})",
                   desc.name,
                   desc.width,
                   desc.height,
                   static_cast<int>(result));
        return std::nullopt;
    }
    device.setObjectName(VK_OBJECT_TYPE_IMAGE, depth.m_image, desc.name);

    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = depth.m_image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = desc.format;
    view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    view_info.subresourceRange.levelCount = 1;
    view_info.subresourceRange.layerCount = 1;
    result = vkCreateImageView(device.handle(), &view_info, nullptr, &depth.m_view);
    if (result != VK_SUCCESS) {
        depth.m_view = VK_NULL_HANDLE;
        log::error(kLogCategory,
                   "Failed to create the view of depth buffer {} (VkResult {})",
                   desc.name,
                   static_cast<int>(result));
        return std::nullopt; // 作った image は depth のデストラクタで破棄される
    }
    device.setObjectName(VK_OBJECT_TYPE_IMAGE_VIEW, depth.m_view, std::format("{} view", desc.name));
    return depth;
}

DepthBuffer::~DepthBuffer()
{
    reset();
}

DepthBuffer::DepthBuffer(DepthBuffer&& other) noexcept
    : m_device(std::exchange(other.m_device, VK_NULL_HANDLE))
    , m_allocator(std::exchange(other.m_allocator, nullptr))
    , m_image(std::exchange(other.m_image, VK_NULL_HANDLE))
    , m_allocation(std::exchange(other.m_allocation, nullptr))
    , m_view(std::exchange(other.m_view, VK_NULL_HANDLE))
    , m_format(std::exchange(other.m_format, VK_FORMAT_UNDEFINED))
{}

DepthBuffer& DepthBuffer::operator=(DepthBuffer&& other) noexcept
{
    if (this != &other) {
        reset();
        m_device = std::exchange(other.m_device, VK_NULL_HANDLE);
        m_allocator = std::exchange(other.m_allocator, nullptr);
        m_image = std::exchange(other.m_image, VK_NULL_HANDLE);
        m_allocation = std::exchange(other.m_allocation, nullptr);
        m_view = std::exchange(other.m_view, VK_NULL_HANDLE);
        m_format = std::exchange(other.m_format, VK_FORMAT_UNDEFINED);
    }
    return *this;
}

void DepthBuffer::reset() noexcept
{
    // view を先に、image を後に破棄する
    if (m_view != VK_NULL_HANDLE) {
        vkDestroyImageView(m_device, m_view, nullptr);
        m_view = VK_NULL_HANDLE;
    }
    if (m_image != VK_NULL_HANDLE) {
        vmaDestroyImage(m_allocator, m_image, m_allocation);
        m_image = VK_NULL_HANDLE;
        m_allocation = nullptr;
    }
}

VkImageMemoryBarrier2 depthAttachmentBarrier(VkImage image) noexcept
{
    VkImageMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.layerCount = 1;
    // 前の中身は要らない（全体をクリアする）ので UNDEFINED から移す
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    // 前のフレームの深度の書き込みが終わってから、このフレームでクリアして書く
    barrier.srcStageMask = kDepthStages;
    barrier.srcAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    barrier.dstStageMask = kDepthStages;
    barrier.dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT
                            | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    return barrier;
}

VkRenderingAttachmentInfo depthAttachmentInfo(VkImageView view) noexcept
{
    VkRenderingAttachmentInfo attachment{};
    attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    attachment.imageView = view;
    attachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    // 表示用の深度は描き終わったら要らない（ペイントの深度パスでは残す。ADR-009）
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachment.clearValue.depthStencil.depth = kDepthClearValue;
    return attachment;
}

} // namespace ppa3d::rhi::vk
