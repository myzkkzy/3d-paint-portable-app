// vk::Device の rhi::Device としての実装（#36、ADR-030）
//   リソースは既存の RAII の型（Buffer・Texture など）で作り、種類ごとのプールに入れてハンドルを返す。

#include "core/Log.h"
#include "core/SpanAt.h"
#include "rhi/InitError.h"
#include "rhi/vulkan/Convert.h"
#include "rhi/vulkan/Device.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

/// 無い・破棄済み・古いハンドルを渡されたことを知らせる（命令は無視する）
void logInvalidHandle(std::string_view what, std::string_view operation)
{
    log::error(kLogCategory, "{} ignored: the {} handle is invalid or destroyed", operation, what);
}

/// value があればプールに入れてハンドルを返す。無ければ無効なハンドル
template<class T, class Tag>
Handle<Tag> insertIfPresent(ResourcePool<T, Tag>& pool, std::optional<T> value)
{
    if (!value) {
        return Handle<Tag>{};
    }
    return pool.insert(std::move(*value));
}

/// プールから破棄する。無いハンドルなら知らせる（無効なハンドルは何もしない。作れなかったものの後始末を簡単にする）
template<class T, class Tag>
void removeFrom(ResourcePool<T, Tag>& pool, Handle<Tag> handle, std::string_view what)
{
    if (!handle.valid()) {
        return;
    }
    if (!pool.remove(handle)) {
        logInvalidHandle(what, "Destroy");
    }
}

} // namespace

// バッファ

BufferHandle Device::createBuffer(const rhi::BufferDesc& desc)
{
    return insertIfPresent(m_buffers,
                           Buffer::create(*this,
                                          BufferDesc{.size = desc.size,
                                                     .usage = toVkBufferUsage(desc.usage),
                                                     .memory = toBufferMemory(desc.memory),
                                                     .name = desc.name}));
}

void Device::destroyBuffer(BufferHandle buffer)
{
    removeFrom(m_buffers, buffer, "buffer");
}

bool Device::writeBuffer(BufferHandle buffer, std::span<const std::byte> data, std::uint64_t offset)
{
    const Buffer* target = m_buffers.get(buffer);
    if (target == nullptr) {
        logInvalidHandle("buffer", "writeBuffer");
        return false;
    }
    return target->write(data, offset);
}

bool Device::uploadBuffer(BufferHandle buffer, std::span<const std::byte> data, std::uint64_t offset)
{
    const Buffer* target = m_buffers.get(buffer);
    if (target == nullptr) {
        logInvalidHandle("buffer", "uploadBuffer");
        return false;
    }
    Uploader* sender = uploader();
    return sender != nullptr && sender->upload(*target, data, offset);
}

// テクスチャ

TextureHandle Device::createTexture(const rhi::TextureDesc& desc)
{
    const VkFormat format = toVkFormat(desc.format);
    if (format == VK_FORMAT_UNDEFINED) {
        log::error(kLogCategory, "Cannot create texture {}: the format is not supported", desc.name);
        return TextureHandle{};
    }
    std::optional<Texture> texture = Texture::create(*this,
                                                     TextureDesc{.width = desc.width,
                                                                 .height = desc.height,
                                                                 .format = format,
                                                                 .usage = toVkImageUsage(desc.usage),
                                                                 .mipLevels = desc.mipLevels,
                                                                 .name = desc.name});
    if (!texture) {
        return TextureHandle{};
    }
    // 作った直後から、透明な黒でシェーダーから読める状態にする（描画先も、前の中身に重ねられるように）
    Uploader* sender = uploader();
    if (sender == nullptr || !sender->clear(*texture)) {
        log::error(kLogCategory, "Cannot clear the new texture {}", desc.name);
        return TextureHandle{};
    }
    return m_textures.insert(std::move(*texture));
}

void Device::destroyTexture(TextureHandle texture)
{
    removeFrom(m_textures, texture, "texture");
}

bool Device::uploadTexture(TextureHandle texture, std::span<const std::byte> data)
{
    const Texture* target = m_textures.get(texture);
    if (target == nullptr) {
        logInvalidHandle("texture", "uploadTexture");
        return false;
    }
    Uploader* sender = uploader();
    return sender != nullptr && sender->upload(*target, data);
}

std::uint32_t Device::maxTextureDimension() const noexcept
{
    return m_gpu.maxImageDimension2D;
}

Format Device::depthTextureFormat() const noexcept
{
    return fromVkFormat(m_depthFormat);
}

// テクスチャの読み戻し

ReadbackHandle Device::beginReadback(TextureHandle texture)
{
    const Texture* source = m_textures.get(texture);
    if (source == nullptr) {
        logInvalidHandle("texture", "beginReadback");
        return ReadbackHandle{};
    }
    std::unique_ptr<TextureReadback> readback = TextureReadback::begin(*this, *source);
    return readback != nullptr ? m_readbacks.insert(std::move(readback)) : ReadbackHandle{};
}

ReadbackStatus Device::readbackStatus(ReadbackHandle readback)
{
    const std::unique_ptr<TextureReadback>* target = m_readbacks.get(readback);
    if (target == nullptr) {
        logInvalidHandle("readback", "readbackStatus");
        return ReadbackStatus::Failed;
    }
    return (*target)->status();
}

bool Device::copyReadback(ReadbackHandle readback, std::span<std::byte> out)
{
    const std::unique_ptr<TextureReadback>* target = m_readbacks.get(readback);
    if (target == nullptr) {
        logInvalidHandle("readback", "copyReadback");
        return false;
    }
    return (*target)->copyTo(out);
}

void Device::destroyReadback(ReadbackHandle readback)
{
    removeFrom(m_readbacks, readback, "readback");
}

// サンプラー

SamplerHandle Device::createSampler(const rhi::SamplerDesc& desc)
{
    return insertIfPresent(m_samplers, Sampler::create(*this, desc));
}

void Device::destroySampler(SamplerHandle sampler)
{
    removeFrom(m_samplers, sampler, "sampler");
}

// シェーダー

ShaderHandle Device::createShader(std::span<const std::uint32_t> spirv, std::string_view name)
{
    return insertIfPresent(m_shaders, ShaderModule::create(*this, spirv, name));
}

ShaderHandle Device::loadShader(const std::filesystem::path& path)
{
    try {
        return m_shaders.insert(ShaderModule::load(*this, path));
    } catch (const InitError& error) {
        log::error(kLogCategory, "{}", error.what());
        return ShaderHandle{};
    }
}

void Device::destroyShader(ShaderHandle shader)
{
    removeFrom(m_shaders, shader, "shader");
}

// BindGroup

BindGroupLayoutHandle Device::createBindGroupLayout(std::span<const BindGroupLayoutEntry> entries,
                                                    std::string_view name)
{
    return insertIfPresent(m_bindGroupLayouts, BindGroupLayout::create(*this, entries, name));
}

void Device::destroyBindGroupLayout(BindGroupLayoutHandle layout)
{
    removeFrom(m_bindGroupLayouts, layout, "bind group layout");
}

BindGroupHandle Device::createBindGroup(BindGroupLayoutHandle layout,
                                        std::span<const BindGroupEntry> entries,
                                        std::string_view name)
{
    const BindGroupLayout* group_layout = m_bindGroupLayouts.get(layout);
    if (group_layout == nullptr) {
        logInvalidHandle("bind group layout", "createBindGroup");
        return BindGroupHandle{};
    }
    std::vector<BoundResource> resources;
    resources.reserve(entries.size());
    for (const BindGroupEntry& entry : entries) {
        if (entry.texture.valid() || entry.sampler.valid()) {
            const Texture* texture = m_textures.get(entry.texture);
            const Sampler* bound_sampler = m_samplers.get(entry.sampler);
            if (texture == nullptr || bound_sampler == nullptr) {
                logInvalidHandle("texture or sampler", "createBindGroup");
                return BindGroupHandle{};
            }
            resources.push_back(BoundResource{.binding = entry.binding,
                                              .texture = texture,
                                              .sampler = bound_sampler});
            continue;
        }
        const Buffer* bound = m_buffers.get(entry.buffer);
        if (bound == nullptr) {
            logInvalidHandle("buffer", "createBindGroup");
            return BindGroupHandle{};
        }
        resources.push_back(BoundResource{.binding = entry.binding,
                                          .buffer = bound,
                                          .offset = entry.offset,
                                          .size = entry.size});
    }
    return insertIfPresent(m_bindGroups, BindGroup::create(*this, *group_layout, resources, name));
}

void Device::destroyBindGroup(BindGroupHandle group)
{
    removeFrom(m_bindGroups, group, "bind group");
}

// パイプライン

PipelineHandle Device::createGraphicsPipeline(const rhi::GraphicsPipelineDesc& desc)
{
    const ShaderModule* vertex = m_shaders.get(desc.vertexShader);
    const ShaderModule* fragment = m_shaders.get(desc.fragmentShader);
    if (vertex == nullptr || fragment == nullptr) {
        logInvalidHandle("shader", "createGraphicsPipeline");
        return PipelineHandle{};
    }

    std::vector<VkVertexInputBindingDescription> bindings;
    bindings.reserve(desc.vertexBindings.size());
    for (const VertexBinding& binding : desc.vertexBindings) {
        bindings.push_back(VkVertexInputBindingDescription{
            .binding = binding.binding,
            .stride = binding.stride,
            .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
        });
    }
    std::vector<VkVertexInputAttributeDescription> attributes;
    attributes.reserve(desc.vertexAttributes.size());
    for (const VertexAttribute& attribute : desc.vertexAttributes) {
        attributes.push_back(VkVertexInputAttributeDescription{
            .location = attribute.location,
            .binding = attribute.binding,
            .format = toVkFormat(attribute.format),
            .offset = attribute.offset,
        });
    }
    std::vector<VkDescriptorSetLayout> set_layouts;
    set_layouts.reserve(desc.bindGroupLayouts.size());
    for (const BindGroupLayoutHandle handle : desc.bindGroupLayouts) {
        const BindGroupLayout* layout = m_bindGroupLayouts.get(handle);
        if (layout == nullptr) {
            logInvalidHandle("bind group layout", "createGraphicsPipeline");
            return PipelineHandle{};
        }
        set_layouts.push_back(layout->handle());
    }
    std::vector<VkPushConstantRange> push_constants;
    push_constants.reserve(desc.pushConstantRanges.size());
    for (const PushConstantRange& range : desc.pushConstantRanges) {
        push_constants.push_back(VkPushConstantRange{
            .stageFlags = toVkShaderStages(range.stages),
            .offset = range.offset,
            .size = range.size,
        });
    }

    GraphicsPipelineDesc vk_desc;
    vk_desc.vertexShader = vertex->handle();
    vk_desc.fragmentShader = fragment->handle();
    vk_desc.colorFormat = toVkFormat(desc.targets.color);
    vk_desc.depthFormat = toVkFormat(desc.targets.depth);
    vk_desc.depthTest = desc.depthTest;
    vk_desc.vertexBindings = bindings;
    vk_desc.vertexAttributes = attributes;
    vk_desc.setLayouts = set_layouts;
    vk_desc.pushConstantRanges = push_constants;
    vk_desc.cullMode = toVkCullMode(desc.cullMode);
    vk_desc.blend = desc.blend;
    vk_desc.name = desc.name;
    return insertIfPresent(m_pipelines, GraphicsPipeline::create(*this, vk_desc));
}

void Device::destroyPipeline(PipelineHandle pipeline)
{
    removeFrom(m_pipelines, pipeline, "pipeline");
}

bool Device::waitIdle()
{
    const VkResult result = vkDeviceWaitIdle(m_device);
    if (result != VK_SUCCESS) {
        log::error(kLogCategory, "vkDeviceWaitIdle failed (VkResult {})", static_cast<int>(result));
        return false;
    }
    return true;
}

Format Device::depthTargetFormat() const noexcept
{
    return fromVkFormat(m_depthFormat);
}

GpuMemoryStatus Device::memoryStatus() const
{
    // GPU 側のメモリ（DEVICE_LOCAL のヒープ）を合計する。オンボード GPU では、メインメモリのうち
    // GPU が使える分が DEVICE_LOCAL のヒープになる。外部 GPU の CPU 側のヒープ（Undo のタイル）は数えない
    GpuMemoryStatus status{.usedBytes = 0,
                           .budgetBytes = 0,
                           .budgetFromDriver = m_memoryBudget,
                           .allocationFailures = m_allocationFailures};
    const VkPhysicalDeviceMemoryProperties* properties = nullptr;
    vmaGetMemoryProperties(m_allocator, &properties);
    if (properties == nullptr) {
        return status;
    }
    // VK_EXT_memory_budget の値は、VMA がフレームの番号を進めたときにドライバから取り直す
    vmaSetCurrentFrameIndex(m_allocator, ++m_budgetQueries);
    std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> budgets{};
    vmaGetHeapBudgets(m_allocator, budgets.data());
    const auto heaps = std::span(properties->memoryHeaps).first(properties->memoryHeapCount);
    for (std::size_t i = 0; i < heaps.size(); ++i) {
        if ((core::spanAt(heaps, i).flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0) {
            continue;
        }
        status.usedBytes += budgets.at(i).usage;
        status.budgetBytes += budgets.at(i).budget;
    }
    return status;
}

const Buffer* Device::buffer(BufferHandle handle) const noexcept
{
    return m_buffers.get(handle);
}

const Texture* Device::texture(TextureHandle handle) const noexcept
{
    return m_textures.get(handle);
}

const GraphicsPipeline* Device::pipeline(PipelineHandle handle) const noexcept
{
    return m_pipelines.get(handle);
}

const BindGroup* Device::bindGroup(BindGroupHandle handle) const noexcept
{
    return m_bindGroups.get(handle);
}

const Sampler* Device::sampler(SamplerHandle handle) const noexcept
{
    return m_samplers.get(handle);
}

Uploader* Device::uploader()
{
    if (!m_uploader) {
        m_uploader = Uploader::create(*this);
    }
    return m_uploader ? &*m_uploader : nullptr;
}

void Device::destroyResources() noexcept
{
    // 使う側から順に：読み戻し（テクスチャを読む）→ pipeline（set layout を使う）→ bind group（バッファを指す）→ set layout → シェーダー → メモリ
    m_readbacks.clear();
    m_pipelines.clear();
    m_bindGroups.clear();
    m_bindGroupLayouts.clear();
    m_shaders.clear();
    m_samplers.clear();
    m_textures.clear();
    m_buffers.clear();
    m_uploader.reset();
}

} // namespace ppa3d::rhi::vk
