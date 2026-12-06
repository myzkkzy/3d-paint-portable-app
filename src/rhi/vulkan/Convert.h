#pragma once

// rhi の値の型と Vulkan の型の変換（#36、ADR-030）

#include "rhi/Types.h"
#include "rhi/vulkan/Buffer.h"

#include <volk.h>

namespace ppa3d::rhi::vk {

/// 対応していない値は VK_FORMAT_UNDEFINED
[[nodiscard]] VkFormat toVkFormat(Format format) noexcept;
/// rhi に無い形式は Format::Undefined
[[nodiscard]] Format fromVkFormat(VkFormat format) noexcept;

[[nodiscard]] VkBufferUsageFlags toVkBufferUsage(BufferUsage usage) noexcept;
[[nodiscard]] BufferMemory toBufferMemory(MemoryUsage memory) noexcept;
[[nodiscard]] VkImageUsageFlags toVkImageUsage(TextureUsage usage) noexcept;
[[nodiscard]] VkShaderStageFlags toVkShaderStages(ShaderStage stages) noexcept;
[[nodiscard]] VkCullModeFlags toVkCullMode(CullMode mode) noexcept;
[[nodiscard]] VkIndexType toVkIndexType(IndexType type) noexcept;
[[nodiscard]] VkDescriptorType toVkDescriptorType(BindingType type) noexcept;
[[nodiscard]] VkFilter toVkFilter(Filter filter) noexcept;
[[nodiscard]] VkSamplerAddressMode toVkAddressMode(AddressMode mode) noexcept;

} // namespace ppa3d::rhi::vk
