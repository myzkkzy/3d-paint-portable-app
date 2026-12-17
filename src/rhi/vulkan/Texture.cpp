#include "rhi/vulkan/Texture.h"

#include "core/Log.h"
#include "rhi/vulkan/Device.h"

#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

/// format の縮小コピーでミップマップを作れるか（blit の元・先とリニア補間）
bool supportsMipmapBlit(const Device& device, VkFormat format)
{
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(device.physicalDevice(), format, &properties);
    constexpr VkFormatFeatureFlags kRequired = VK_FORMAT_FEATURE_BLIT_SRC_BIT
                                               | VK_FORMAT_FEATURE_BLIT_DST_BIT
                                               | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    return (properties.optimalTilingFeatures & kRequired) == kRequired;
}

} // namespace

bool isDepthFormat(VkFormat format) noexcept
{
    return format == VK_FORMAT_D16_UNORM || format == VK_FORMAT_X8_D24_UNORM_PACK32
           || format == VK_FORMAT_D32_SFLOAT;
}

std::uint32_t texelSize(VkFormat format) noexcept
{
    switch (format) {
    case VK_FORMAT_R8_UNORM:
        return 1;
    case VK_FORMAT_D16_UNORM:
        return 2;
    case VK_FORMAT_X8_D24_UNORM_PACK32:
    case VK_FORMAT_D32_SFLOAT:
        return 4;
    case VK_FORMAT_R8G8_UNORM:
    case VK_FORMAT_R16_UNORM:
        return 2;
    case VK_FORMAT_R8G8B8A8_UNORM:
    case VK_FORMAT_R8G8B8A8_SRGB:
    case VK_FORMAT_B8G8R8A8_UNORM:
    case VK_FORMAT_B8G8R8A8_SRGB:
    case VK_FORMAT_R16G16_UNORM:
    case VK_FORMAT_R16G16_SFLOAT:
    case VK_FORMAT_R32_SFLOAT:
        return 4;
    case VK_FORMAT_R16G16B16A16_UNORM:
    case VK_FORMAT_R16G16B16A16_SFLOAT:
        return 4 * 2; // 4 チャンネル × 2 バイト
    case VK_FORMAT_R32G32B32A32_SFLOAT:
        return 4 * 4; // 4 チャンネル × 4 バイト
    default:
        return 0;
    }
}

std::optional<Texture> Texture::create(const Device& device, const TextureDesc& desc)
{
    if (desc.width == 0 || desc.height == 0) {
        log::error(kLogCategory, "Texture {} has no size", desc.name);
        return std::nullopt;
    }
    if (texelSize(desc.format) == 0) {
        log::error(kLogCategory,
                   "Texture {} uses an unsupported format ({})",
                   desc.name,
                   static_cast<int>(desc.format));
        return std::nullopt;
    }
    const bool depth = isDepthFormat(desc.format);
    std::uint32_t mip_levels = desc.mipLevels == 0 || depth ? 1U : desc.mipLevels;
    if (mip_levels > 1 && !supportsMipmapBlit(device, desc.format)) {
        log::warning(kLogCategory,
                     "Texture {}: the GPU cannot blit format {}, so it has no mipmaps",
                     desc.name,
                     static_cast<int>(desc.format));
        mip_levels = 1;
    }
    VkImageUsageFlags usage = desc.usage | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (mip_levels > 1) {
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT; // 縮小コピーの元
    }

    VkImageCreateInfo image_info{};
    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = desc.format;
    image_info.extent = VkExtent3D{.width = desc.width, .height = desc.height, .depth = 1};
    image_info.mipLevels = mip_levels;
    image_info.arrayLayers = 1;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = usage;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo alloc_info{};
    alloc_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    Texture texture;
    texture.m_device = device.handle();
    texture.m_allocator = device.allocator();
    texture.m_format = desc.format;
    texture.m_width = desc.width;
    texture.m_height = desc.height;
    texture.m_mipLevels = mip_levels;
    texture.m_colorTarget = (desc.usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) != 0;
    texture.m_depthTarget = (desc.usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0;
    texture.m_aspect = depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    texture.m_name = desc.name;

    VkResult result = vmaCreateImage(device.allocator(),
                                     &image_info,
                                     &alloc_info,
                                     &texture.m_image,
                                     &texture.m_allocation,
                                     nullptr);
    if (result != VK_SUCCESS) {
        texture.m_image = VK_NULL_HANDLE;
        texture.m_allocation = nullptr;
        if (result == VK_ERROR_OUT_OF_DEVICE_MEMORY || result == VK_ERROR_OUT_OF_HOST_MEMORY) {
            device.noteAllocationFailure(); // メモリが足りない（#102）。app が利用者に知らせる
        }
        log::error(kLogCategory,
                   "Failed to create texture {} ({}x{}, VkResult {})",
                   desc.name,
                   desc.width,
                   desc.height,
                   static_cast<int>(result));
        return std::nullopt;
    }
    device.setObjectName(VK_OBJECT_TYPE_IMAGE, texture.m_image, desc.name);

    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = texture.m_image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = desc.format;
    view_info.subresourceRange.aspectMask = texture.m_aspect;
    view_info.subresourceRange.levelCount = mip_levels;
    view_info.subresourceRange.layerCount = 1;
    result = vkCreateImageView(device.handle(), &view_info, nullptr, &texture.m_view);
    if (result != VK_SUCCESS) {
        texture.m_view = VK_NULL_HANDLE;
        log::error(kLogCategory,
                   "Failed to create the view of texture {} (VkResult {})",
                   desc.name,
                   static_cast<int>(result));
        return std::nullopt; // 作った image は texture のデストラクタで破棄される
    }
    device.setObjectName(VK_OBJECT_TYPE_IMAGE_VIEW,
                         texture.m_view,
                         std::format("{} view", desc.name));

    // 描画先（dynamic rendering）の view は 1 段だけを見る必要がある。段ごとに作る（#107）
    if (texture.m_colorTarget && mip_levels > 1) {
        view_info.subresourceRange.levelCount = 1;
        texture.m_levelViews.reserve(mip_levels);
        for (std::uint32_t level = 0; level < mip_levels; ++level) {
            view_info.subresourceRange.baseMipLevel = level;
            VkImageView level_view = VK_NULL_HANDLE;
            result = vkCreateImageView(device.handle(), &view_info, nullptr, &level_view);
            if (result != VK_SUCCESS) {
                log::error(kLogCategory,
                           "Failed to create the attachment view {} of texture {} (VkResult {})",
                           level,
                           desc.name,
                           static_cast<int>(result));
                return std::nullopt; // 作った view は texture のデストラクタで破棄される
            }
            texture.m_levelViews.push_back(level_view);
            device.setObjectName(VK_OBJECT_TYPE_IMAGE_VIEW,
                                 level_view,
                                 std::format("{} attachment view {}", desc.name, level));
        }
    }

    log::debug(kLogCategory,
               "Texture created: {} ({}x{}, {} mip levels)",
               desc.name,
               desc.width,
               desc.height,
               mip_levels);
    return texture;
}

Texture::~Texture()
{
    reset();
}

Texture::Texture(Texture&& other) noexcept
    : m_device(std::exchange(other.m_device, VK_NULL_HANDLE))
    , m_allocator(std::exchange(other.m_allocator, nullptr))
    , m_image(std::exchange(other.m_image, VK_NULL_HANDLE))
    , m_allocation(std::exchange(other.m_allocation, nullptr))
    , m_view(std::exchange(other.m_view, VK_NULL_HANDLE))
    , m_levelViews(std::exchange(other.m_levelViews, {}))
    , m_format(std::exchange(other.m_format, VK_FORMAT_UNDEFINED))
    , m_width(std::exchange(other.m_width, 0))
    , m_height(std::exchange(other.m_height, 0))
    , m_mipLevels(std::exchange(other.m_mipLevels, 1))
    , m_colorTarget(std::exchange(other.m_colorTarget, false))
    , m_depthTarget(std::exchange(other.m_depthTarget, false))
    , m_aspect(std::exchange(other.m_aspect, VK_IMAGE_ASPECT_COLOR_BIT))
    , m_name(std::move(other.m_name))
{}

Texture& Texture::operator=(Texture&& other) noexcept
{
    if (this != &other) {
        reset();
        m_device = std::exchange(other.m_device, VK_NULL_HANDLE);
        m_allocator = std::exchange(other.m_allocator, nullptr);
        m_image = std::exchange(other.m_image, VK_NULL_HANDLE);
        m_allocation = std::exchange(other.m_allocation, nullptr);
        m_view = std::exchange(other.m_view, VK_NULL_HANDLE);
        m_levelViews = std::exchange(other.m_levelViews, {});
        m_format = std::exchange(other.m_format, VK_FORMAT_UNDEFINED);
        m_width = std::exchange(other.m_width, 0);
        m_height = std::exchange(other.m_height, 0);
        m_mipLevels = std::exchange(other.m_mipLevels, 1);
        m_colorTarget = std::exchange(other.m_colorTarget, false);
        m_depthTarget = std::exchange(other.m_depthTarget, false);
        m_aspect = std::exchange(other.m_aspect, VK_IMAGE_ASPECT_COLOR_BIT);
        m_name = std::move(other.m_name);
    }
    return *this;
}

VkDeviceSize Texture::byteSize() const noexcept
{
    return static_cast<VkDeviceSize>(m_width) * m_height * texelSize(m_format);
}

void Texture::reset() noexcept
{
    // view を先に、image を後に破棄する
    for (const VkImageView level_view : m_levelViews) {
        vkDestroyImageView(m_device, level_view, nullptr);
    }
    m_levelViews.clear();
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

} // namespace ppa3d::rhi::vk
