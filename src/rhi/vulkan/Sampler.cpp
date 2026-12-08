#include "rhi/vulkan/Sampler.h"

#include "core/Log.h"
#include "rhi/vulkan/Convert.h"
#include "rhi/vulkan/Device.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

} // namespace

std::optional<Sampler> Sampler::create(const Device& device, const SamplerDesc& desc)
{
    const VkFilter filter = toVkFilter(desc.filter);
    const VkSamplerAddressMode address = toVkAddressMode(desc.addressMode);
    VkSamplerCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    info.magFilter = filter;
    info.minFilter = filter;
    info.mipmapMode = desc.filter == Filter::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR
                                                    : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    info.addressModeU = address;
    info.addressModeV = address;
    info.addressModeW = address;
    info.minLod = 0.0F;
    // 0 段目だけを読むなら、詳細度の上限を 0 にする
    info.maxLod = desc.mipmaps ? VK_LOD_CLAMP_NONE : 0.0F;
    if (desc.mipmaps) {
        info.mipLodBias = desc.mipLodBias;
        info.maxAnisotropy = std::min(desc.maxAnisotropy, device.maxSamplerAnisotropy());
        info.anisotropyEnable = info.maxAnisotropy > 1.0F ? VK_TRUE : VK_FALSE;
    }
    info.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;

    Sampler sampler;
    sampler.m_device = device.handle();
    const VkResult result = vkCreateSampler(device.handle(), &info, nullptr, &sampler.m_sampler);
    if (result != VK_SUCCESS) {
        sampler.m_sampler = VK_NULL_HANDLE;
        log::error(kLogCategory,
                   "vkCreateSampler failed for {} (VkResult {})",
                   desc.name,
                   static_cast<int>(result));
        return std::nullopt;
    }
    device.setObjectName(VK_OBJECT_TYPE_SAMPLER, sampler.m_sampler, desc.name);
    return sampler;
}

Sampler::~Sampler()
{
    reset();
}

Sampler::Sampler(Sampler&& other) noexcept
    : m_device(std::exchange(other.m_device, VK_NULL_HANDLE))
    , m_sampler(std::exchange(other.m_sampler, VK_NULL_HANDLE))
{}

Sampler& Sampler::operator=(Sampler&& other) noexcept
{
    if (this != &other) {
        reset();
        m_device = std::exchange(other.m_device, VK_NULL_HANDLE);
        m_sampler = std::exchange(other.m_sampler, VK_NULL_HANDLE);
    }
    return *this;
}

void Sampler::reset() noexcept
{
    if (m_sampler != VK_NULL_HANDLE) {
        vkDestroySampler(m_device, m_sampler, nullptr);
        m_sampler = VK_NULL_HANDLE;
    }
}

} // namespace ppa3d::rhi::vk
