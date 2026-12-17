#include "rhi/vulkan/Convert.h"

#include <array>
#include <utility>

namespace ppa3d::rhi::vk {

namespace {

/// rhi::Format と VkFormat の対応（Undefined 以外）
constexpr std::array kFormats{
    std::pair{Format::R8Unorm, VK_FORMAT_R8_UNORM},
    std::pair{Format::R8G8Unorm, VK_FORMAT_R8G8_UNORM},
    std::pair{Format::R16Unorm, VK_FORMAT_R16_UNORM},
    std::pair{Format::R16G16Unorm, VK_FORMAT_R16G16_UNORM},
    std::pair{Format::R8G8B8A8Unorm, VK_FORMAT_R8G8B8A8_UNORM},
    std::pair{Format::R8G8B8A8Srgb, VK_FORMAT_R8G8B8A8_SRGB},
    std::pair{Format::B8G8R8A8Unorm, VK_FORMAT_B8G8R8A8_UNORM},
    std::pair{Format::B8G8R8A8Srgb, VK_FORMAT_B8G8R8A8_SRGB},
    std::pair{Format::R16G16Float, VK_FORMAT_R16G16_SFLOAT},
    std::pair{Format::R16G16B16A16Float, VK_FORMAT_R16G16B16A16_SFLOAT},
    std::pair{Format::R32G32Float, VK_FORMAT_R32G32_SFLOAT},
    std::pair{Format::R32G32B32Float, VK_FORMAT_R32G32B32_SFLOAT},
    std::pair{Format::R32G32B32A32Float, VK_FORMAT_R32G32B32A32_SFLOAT},
    std::pair{Format::D16Unorm, VK_FORMAT_D16_UNORM},
    std::pair{Format::X8D24UnormPack32, VK_FORMAT_X8_D24_UNORM_PACK32},
    std::pair{Format::D32Float, VK_FORMAT_D32_SFLOAT},
};

} // namespace

VkFormat toVkFormat(Format format) noexcept
{
    for (const auto& [rhi_format, vk_format] : kFormats) {
        if (rhi_format == format) {
            return vk_format;
        }
    }
    return VK_FORMAT_UNDEFINED;
}

Format fromVkFormat(VkFormat format) noexcept
{
    for (const auto& [rhi_format, vk_format] : kFormats) {
        if (vk_format == format) {
            return rhi_format;
        }
    }
    return Format::Undefined;
}

VkBufferUsageFlags toVkBufferUsage(BufferUsage usage) noexcept
{
    VkBufferUsageFlags flags = 0;
    if (hasAny(usage, BufferUsage::Vertex)) {
        flags |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    }
    if (hasAny(usage, BufferUsage::Index)) {
        flags |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    }
    if (hasAny(usage, BufferUsage::Uniform)) {
        flags |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    }
    if (hasAny(usage, BufferUsage::TransferSource)) {
        flags |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    }
    return flags;
}

BufferMemory toBufferMemory(MemoryUsage memory) noexcept
{
    switch (memory) {
    case MemoryUsage::Device:
        return BufferMemory::Device;
    case MemoryUsage::DeviceOnly:
        return BufferMemory::DeviceOnly;
    case MemoryUsage::HostVisible:
        return BufferMemory::HostVisible;
    case MemoryUsage::HostStorage:
        return BufferMemory::HostStorage;
    }
    return BufferMemory::Device;
}

VkImageUsageFlags toVkImageUsage(TextureUsage usage) noexcept
{
    VkImageUsageFlags flags = 0;
    if (hasAny(usage, TextureUsage::Sampled)) {
        flags |= VK_IMAGE_USAGE_SAMPLED_BIT;
    }
    if (hasAny(usage, TextureUsage::ColorTarget)) {
        flags |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    if (hasAny(usage, TextureUsage::TransferSource)) {
        flags |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    if (hasAny(usage, TextureUsage::DepthTarget)) {
        flags |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    }
    return flags;
}

VkShaderStageFlags toVkShaderStages(ShaderStage stages) noexcept
{
    VkShaderStageFlags flags = 0;
    if (hasAny(stages, ShaderStage::Vertex)) {
        flags |= VK_SHADER_STAGE_VERTEX_BIT;
    }
    if (hasAny(stages, ShaderStage::Fragment)) {
        flags |= VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    return flags;
}

VkCullModeFlags toVkCullMode(CullMode mode) noexcept
{
    switch (mode) {
    case CullMode::None:
        return VK_CULL_MODE_NONE;
    case CullMode::Back:
        return VK_CULL_MODE_BACK_BIT;
    case CullMode::Front:
        return VK_CULL_MODE_FRONT_BIT;
    }
    return VK_CULL_MODE_NONE;
}

VkIndexType toVkIndexType(IndexType type) noexcept
{
    return type == IndexType::Uint16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32;
}

VkDescriptorType toVkDescriptorType(BindingType type) noexcept
{
    switch (type) {
    case BindingType::UniformBuffer:
        return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    case BindingType::SampledTexture:
        return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    }
    return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
}

VkFilter toVkFilter(Filter filter) noexcept
{
    return filter == Filter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
}

VkSamplerAddressMode toVkAddressMode(AddressMode mode) noexcept
{
    return mode == AddressMode::ClampToEdge ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE
                                            : VK_SAMPLER_ADDRESS_MODE_REPEAT;
}

} // namespace ppa3d::rhi::vk
