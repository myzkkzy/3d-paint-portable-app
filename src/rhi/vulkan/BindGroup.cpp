#include "rhi/vulkan/BindGroup.h"

#include "core/Log.h"
#include "rhi/vulkan/Buffer.h"
#include "rhi/vulkan/Convert.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Sampler.h"
#include "rhi/vulkan/Texture.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

/// resources が layout のすべての binding にちょうど 1 つずつあり、種類が合うか
/// （未設定の descriptor は Validation のエラーになる）
bool matchesLayout(std::span<const BindGroupLayoutEntry> entries,
                   std::span<const BoundResource> resources)
{
    if (resources.size() != entries.size()) {
        return false;
    }
    return std::ranges::all_of(entries, [&](const BindGroupLayoutEntry& entry) {
        const bool is_texture = entry.type == BindingType::SampledTexture;
        return std::ranges::count_if(resources,
                                     [&](const BoundResource& bound) {
                                         const bool has_texture = bound.texture != nullptr
                                                                  && bound.sampler != nullptr;
                                         const bool has_buffer = bound.buffer != nullptr;
                                         return bound.binding == entry.binding
                                                && (is_texture ? has_texture : has_buffer);
                                     })
               == 1;
    });
}

/// layout の binding の種類ごとの数
std::vector<VkDescriptorPoolSize> poolSizes(std::span<const BindGroupLayoutEntry> entries)
{
    std::vector<VkDescriptorPoolSize> sizes;
    for (const BindGroupLayoutEntry& entry : entries) {
        const VkDescriptorType type = toVkDescriptorType(entry.type);
        const auto found = std::ranges::find(sizes, type, &VkDescriptorPoolSize::type);
        if (found != sizes.end()) {
            ++found->descriptorCount;
        } else {
            sizes.push_back(VkDescriptorPoolSize{.type = type, .descriptorCount = 1});
        }
    }
    return sizes;
}

} // namespace

std::optional<BindGroupLayout> BindGroupLayout::create(const Device& device,
                                                       std::span<const BindGroupLayoutEntry> entries,
                                                       std::string_view name)
{
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    bindings.reserve(entries.size());
    for (const BindGroupLayoutEntry& entry : entries) {
        bindings.push_back(VkDescriptorSetLayoutBinding{
            .binding = entry.binding,
            .descriptorType = toVkDescriptorType(entry.type),
            .descriptorCount = 1,
            .stageFlags = toVkShaderStages(entry.stages),
            .pImmutableSamplers = nullptr,
        });
    }
    VkDescriptorSetLayoutCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    info.bindingCount = static_cast<std::uint32_t>(bindings.size());
    info.pBindings = bindings.data();

    BindGroupLayout layout;
    layout.m_device = device.handle();
    const VkResult result = vkCreateDescriptorSetLayout(device.handle(),
                                                        &info,
                                                        nullptr,
                                                        &layout.m_layout);
    if (result != VK_SUCCESS) {
        layout.m_layout = VK_NULL_HANDLE;
        log::error(kLogCategory,
                   "vkCreateDescriptorSetLayout failed for {} (VkResult {})",
                   name,
                   static_cast<int>(result));
        return std::nullopt;
    }
    layout.m_entries.assign(entries.begin(), entries.end());
    device.setObjectName(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, layout.m_layout, name);
    return layout;
}

BindGroupLayout::~BindGroupLayout()
{
    reset();
}

BindGroupLayout::BindGroupLayout(BindGroupLayout&& other) noexcept
    : m_device(std::exchange(other.m_device, VK_NULL_HANDLE))
    , m_layout(std::exchange(other.m_layout, VK_NULL_HANDLE))
    , m_entries(std::move(other.m_entries))
{}

BindGroupLayout& BindGroupLayout::operator=(BindGroupLayout&& other) noexcept
{
    if (this != &other) {
        reset();
        m_device = std::exchange(other.m_device, VK_NULL_HANDLE);
        m_layout = std::exchange(other.m_layout, VK_NULL_HANDLE);
        m_entries = std::move(other.m_entries);
    }
    return *this;
}

void BindGroupLayout::reset() noexcept
{
    if (m_layout != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(m_device, m_layout, nullptr);
        m_layout = VK_NULL_HANDLE;
    }
}

std::optional<BindGroup> BindGroup::create(const Device& device,
                                           const BindGroupLayout& layout,
                                           std::span<const BoundResource> resources,
                                           std::string_view name)
{
    if (!matchesLayout(layout.entries(), resources)) {
        log::error(kLogCategory,
                   "Cannot create {}: the resources do not match the layout's bindings",
                   name);
        return std::nullopt;
    }

    BindGroup group;
    group.m_device = device.handle();
    // 種類ごとの数だけ確保できる pool（set は 1 つだけ）
    const std::vector<VkDescriptorPoolSize> pool_sizes = poolSizes(layout.entries());
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = 1;
    pool_info.poolSizeCount = static_cast<std::uint32_t>(pool_sizes.size());
    pool_info.pPoolSizes = pool_sizes.data();
    VkResult result = vkCreateDescriptorPool(device.handle(), &pool_info, nullptr, &group.m_pool);
    if (result != VK_SUCCESS) {
        group.m_pool = VK_NULL_HANDLE;
        log::error(kLogCategory,
                   "vkCreateDescriptorPool failed for {} (VkResult {})",
                   name,
                   static_cast<int>(result));
        return std::nullopt;
    }
    device.setObjectName(VK_OBJECT_TYPE_DESCRIPTOR_POOL, group.m_pool, std::string(name) + " pool");

    const VkDescriptorSetLayout set_layout = layout.handle();
    VkDescriptorSetAllocateInfo allocate_info{};
    allocate_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate_info.descriptorPool = group.m_pool;
    allocate_info.descriptorSetCount = 1;
    allocate_info.pSetLayouts = &set_layout;
    result = vkAllocateDescriptorSets(device.handle(), &allocate_info, &group.m_set);
    if (result != VK_SUCCESS) {
        group.m_set = VK_NULL_HANDLE;
        log::error(kLogCategory,
                   "vkAllocateDescriptorSets failed for {} (VkResult {})",
                   name,
                   static_cast<int>(result));
        return std::nullopt; // pool は group の破棄で解放する
    }
    device.setObjectName(VK_OBJECT_TYPE_DESCRIPTOR_SET, group.m_set, name);

    // 書き込む中身は writes が指すので、先に全部作ってから書く（reserve で並びが動かないようにする）
    std::vector<VkDescriptorBufferInfo> buffer_infos;
    std::vector<VkDescriptorImageInfo> image_infos;
    buffer_infos.reserve(resources.size());
    image_infos.reserve(resources.size());
    std::vector<VkWriteDescriptorSet> writes;
    writes.reserve(resources.size());
    for (const BoundResource& bound : resources) {
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = group.m_set;
        write.dstBinding = bound.binding;
        write.descriptorCount = 1;
        if (bound.texture != nullptr) {
            image_infos.push_back(VkDescriptorImageInfo{
                .sampler = bound.sampler->handle(),
                .imageView = bound.texture->view(),
                .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            });
            write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &image_infos.back();
        } else {
            buffer_infos.push_back(VkDescriptorBufferInfo{
                .buffer = bound.buffer->handle(),
                .offset = bound.offset,
                .range = bound.size == 0 ? VK_WHOLE_SIZE : bound.size,
            });
            write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            write.pBufferInfo = &buffer_infos.back();
        }
        writes.push_back(write);
    }
    vkUpdateDescriptorSets(device.handle(),
                           static_cast<std::uint32_t>(writes.size()),
                           writes.data(),
                           0,
                           nullptr);
    return group;
}

BindGroup::~BindGroup()
{
    reset();
}

BindGroup::BindGroup(BindGroup&& other) noexcept
    : m_device(std::exchange(other.m_device, VK_NULL_HANDLE))
    , m_pool(std::exchange(other.m_pool, VK_NULL_HANDLE))
    , m_set(std::exchange(other.m_set, VK_NULL_HANDLE))
{}

BindGroup& BindGroup::operator=(BindGroup&& other) noexcept
{
    if (this != &other) {
        reset();
        m_device = std::exchange(other.m_device, VK_NULL_HANDLE);
        m_pool = std::exchange(other.m_pool, VK_NULL_HANDLE);
        m_set = std::exchange(other.m_set, VK_NULL_HANDLE);
    }
    return *this;
}

void BindGroup::reset() noexcept
{
    if (m_pool != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(m_device, m_pool, nullptr); // set も一緒に解放される
        m_pool = VK_NULL_HANDLE;
        m_set = VK_NULL_HANDLE;
    }
}

} // namespace ppa3d::rhi::vk
