#include "rhi/vulkan/BindGroup.h"

#include "core/Log.h"
#include "rhi/vulkan/Buffer.h"
#include "rhi/vulkan/Convert.h"
#include "rhi/vulkan/Device.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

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
                                           std::span<const BoundBuffer> buffers,
                                           std::string_view name)
{
    // layout のすべての binding に、ちょうど 1 つずつ結び付ける（未設定の descriptor は Validation のエラーになる）
    const std::vector<BindGroupLayoutEntry>& entries = layout.entries();
    const bool matches = buffers.size() == entries.size()
                         && std::ranges::all_of(entries, [&](const BindGroupLayoutEntry& entry) {
                                return std::ranges::count_if(buffers,
                                                             [&](const BoundBuffer& bound) {
                                                                 return bound.binding
                                                                            == entry.binding
                                                                        && bound.buffer != nullptr;
                                                             })
                                       == 1;
                            });
    if (!matches) {
        log::error(kLogCategory,
                   "Cannot create {}: the buffers do not match the layout's bindings",
                   name);
        return std::nullopt;
    }

    BindGroup group;
    group.m_device = device.handle();

    // 今は UBO だけ（BindingType::UniformBuffer）
    const VkDescriptorPoolSize pool_size{
        .type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .descriptorCount = static_cast<std::uint32_t>(entries.size()),
    };
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = 1;
    pool_info.poolSizeCount = entries.empty() ? 0U : 1U;
    pool_info.pPoolSizes = &pool_size;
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

    std::vector<VkDescriptorBufferInfo> buffer_infos;
    buffer_infos.reserve(buffers.size());
    for (const BoundBuffer& bound : buffers) {
        buffer_infos.push_back(VkDescriptorBufferInfo{
            .buffer = bound.buffer->handle(),
            .offset = bound.offset,
            .range = bound.size == 0 ? VK_WHOLE_SIZE : bound.size,
        });
    }
    std::vector<VkWriteDescriptorSet> writes;
    writes.reserve(buffers.size());
    for (std::size_t i = 0; i < buffers.size(); ++i) {
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = group.m_set;
        write.dstBinding = buffers[i].binding;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        write.pBufferInfo = &buffer_infos[i];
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
