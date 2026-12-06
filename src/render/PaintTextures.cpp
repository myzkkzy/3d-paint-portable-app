#include "render/PaintTextures.h"

#include "core/Log.h"
#include "core/NewDocument.h"
#include "render/ShaderLoading.h"
#include "rhi/CommandList.h"
#include "rhi/Device.h"
#include "rhi/InitError.h"
#include "rhi/Types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace ppa3d::render {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "render";

/// 合成のテクスチャの形式（ベースカラー。ADR-012）
constexpr rhi::Format kCompositeFormat = rhi::Format::R8G8B8A8Srgb;

/// composite.frag の push constant（レイヤーごと）
struct LayerConstants
{
    /// x：不透明度
    glm::vec4 opacity{1.0F};
};

constexpr std::array kPushConstantRanges{
    rhi::PushConstantRange{.stages = rhi::ShaderStage::Fragment,
                           .offset = 0,
                           .size = sizeof(LayerConstants)},
};
/// binding 0 にテクスチャとサンプラー（メッシュの set 1、合成の set 0 で同じ形）
constexpr std::array kTextureLayoutEntries{
    rhi::BindGroupLayoutEntry{.binding = 0,
                              .type = rhi::BindingType::SampledTexture,
                              .stages = rhi::ShaderStage::Fragment},
};

[[noreturn]] void throwResourceError(std::string_view what)
{
    throw rhi::InitError(rhi::InitErrorCode::ResourceCreateFailed,
                         std::format("Failed to create {} for the paint textures", what));
}

/// チャンネルの形式を GPU の形式にする
rhi::Format toRhiFormat(core::ChannelFormat format) noexcept
{
    switch (format) {
    case core::ChannelFormat::Rgba8Srgb:
        return rhi::Format::R8G8B8A8Srgb;
    case core::ChannelFormat::R8Unorm:
        return rhi::Format::R8Unorm;
    case core::ChannelFormat::R16Unorm:
        return rhi::Format::R16Unorm;
    case core::ChannelFormat::Rgba8Unorm:
        return rhi::Format::R8G8B8A8Unorm;
    }
    return rhi::Format::Undefined;
}

rhi::Color toColor(const glm::vec4& value) noexcept
{
    return rhi::Color{.r = value.r, .g = value.g, .b = value.b, .a = value.a};
}

/// texture をサンプラーと組にして、layout（kTextureLayoutEntries）の BindGroup を作る
rhi::BindGroupHandle createTextureGroup(rhi::Device& device,
                                        rhi::BindGroupLayoutHandle layout,
                                        rhi::TextureHandle texture,
                                        rhi::SamplerHandle sampler,
                                        std::string_view name)
{
    const std::array entries{
        rhi::BindGroupEntry{.binding = 0, .texture = texture, .sampler = sampler},
    };
    return device.createBindGroup(layout, entries, name);
}

} // namespace

std::unique_ptr<PaintTextures> PaintTextures::create(rhi::Device& device,
                                                     const std::filesystem::path& shader_dir)
{
    auto textures = std::make_unique<PaintTextures>(Key{}, device);
    textures->createResources(shader_dir);
    return textures;
}

PaintTextures::~PaintTextures()
{
    // 使う側から順に壊す：テクスチャと BindGroup → pipeline → layout → サンプラー → シェーダー
    destroyTextures();
    m_device->destroyPipeline(m_pipeline);
    m_device->destroyBindGroupLayout(m_layerLayout);
    m_device->destroyBindGroupLayout(m_materialLayout);
    m_device->destroySampler(m_layerSampler);
    m_device->destroySampler(m_meshSampler);
    m_device->destroyShader(m_fragmentShader);
    m_device->destroyShader(m_vertexShader);
}

void PaintTextures::createResources(const std::filesystem::path& shader_dir)
{
    m_vertexShader = loadShaderOrThrow(*m_device, shader_dir / "composite.vert.spv");
    m_fragmentShader = loadShaderOrThrow(*m_device, shader_dir / "composite.frag.spv");

    m_meshSampler = m_device->createSampler(rhi::SamplerDesc{.filter = rhi::Filter::Linear,
                                                             .addressMode = rhi::AddressMode::Repeat,
                                                             .mipmaps = true,
                                                             .name = "Paint mesh sampler"});
    m_layerSampler = m_device->createSampler(
        rhi::SamplerDesc{.filter = rhi::Filter::Nearest,
                         .addressMode = rhi::AddressMode::ClampToEdge,
                         .mipmaps = false,
                         .name = "Paint layer sampler"});
    if (!m_meshSampler.valid() || !m_layerSampler.valid()) {
        throwResourceError("samplers");
    }
    m_materialLayout = m_device->createBindGroupLayout(kTextureLayoutEntries,
                                                       "Paint material bind group layout");
    m_layerLayout = m_device->createBindGroupLayout(kTextureLayoutEntries,
                                                    "Paint layer bind group layout");
    if (!m_materialLayout.valid() || !m_layerLayout.valid()) {
        throwResourceError("bind group layouts");
    }

    const std::array layouts{m_layerLayout};
    rhi::GraphicsPipelineDesc desc;
    desc.vertexShader = m_vertexShader;
    desc.fragmentShader = m_fragmentShader;
    desc.targets = rhi::RenderTargetFormats{.color = kCompositeFormat};
    desc.bindGroupLayouts = layouts;
    desc.pushConstantRanges = kPushConstantRanges;
    desc.blend = rhi::BlendState::AlphaBlend;
    desc.name = "Paint composite pipeline";
    m_pipeline = m_device->createGraphicsPipeline(desc);
    if (!m_pipeline.valid()) {
        throwResourceError("the composite pipeline");
    }
}

std::optional<PaintTextures::Composite> PaintTextures::createComposite(std::uint32_t material,
                                                                       rhi::Extent2D size)
{
    const std::string texture_name = std::format("Paint composite texture {}", material);
    Composite composite;
    composite.texture = m_device->createTexture(
        rhi::TextureDesc{.width = size.width,
                         .height = size.height,
                         .format = kCompositeFormat,
                         .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::ColorTarget,
                         .mipLevels = rhi::mipLevelCount(size.width, size.height),
                         .name = texture_name});
    if (!composite.texture.valid()) {
        return std::nullopt;
    }
    const std::string group_name = std::format("Paint material bind group {}", material);
    composite.group = createTextureGroup(*m_device,
                                         m_materialLayout,
                                         composite.texture,
                                         m_meshSampler,
                                         group_name);
    if (!composite.group.valid()) {
        destroyComposite(composite);
        return std::nullopt;
    }
    return composite;
}

void PaintTextures::destroyComposite(const Composite& composite) noexcept
{
    // 無効なハンドルは Device が無視する
    m_device->destroyBindGroup(composite.group);
    m_device->destroyTexture(composite.texture);
}

void PaintTextures::destroyLayerTexture(const LayerTexture& layer) noexcept
{
    m_device->destroyBindGroup(layer.group);
    m_device->destroyTexture(layer.texture);
}

void PaintTextures::destroyTextures() noexcept
{
    for (const Composite& composite : m_composites) {
        destroyComposite(composite);
    }
    m_composites.clear();
    for (const auto& [key, layer] : m_layers) {
        destroyLayerTexture(layer);
    }
    m_layers.clear();
}

bool PaintTextures::rebuild(std::span<const core::Material> materials,
                            const core::Document* document)
{
    destroyTextures();
    m_document = document;

    const std::uint32_t document_size = document != nullptr
                                            ? core::textureSize(document->resolution())
                                            : 0;
    if (document_size > m_device->maxTextureDimension()) {
        // app が GPU の上限に合わせてから作るので、ここには来ない
        log::error(kLogCategory,
                   "The document resolution {} exceeds the GPU limit {}",
                   document_size,
                   m_device->maxTextureDimension());
        m_document = nullptr;
    }

    bool succeeded = true;
    m_composites.reserve(materials.size());
    for (std::uint32_t material = 0; material < materials.size(); ++material) {
        // ドキュメントのテクスチャセットがあれば、その解像度で合成する
        std::optional<std::size_t> texture_set;
        if (m_document != nullptr) {
            const auto& sets = m_document->textureSets();
            for (std::size_t i = 0; i < sets.size(); ++i) {
                if (sets[i].materialIndex == material) {
                    texture_set = i;
                    break;
                }
            }
        }
        const std::uint32_t size = texture_set ? document_size : 1;
        std::optional<Composite> composite = createComposite(material,
                                                             rhi::Extent2D{.width = size,
                                                                           .height = size});
        if (!composite) {
            log::error(kLogCategory,
                       "Cannot create the {} x {} composite texture of material {}",
                       size,
                       size,
                       material);
            succeeded = false;
            composite = Composite{}; // 描かない（番号をそろえるために空で入れる）
        }
        const auto& material_color = materials[material].baseColor;
        composite->baseColor = texture_set
                                   ? m_document->textureSets()[*texture_set]
                                         .baseValues[core::channelIndex(core::Channel::BaseColor)]
                                   : material_color;
        composite->textureSet = texture_set;
        composite->dirty = true;
        m_composites.push_back(*composite);
    }
    return succeeded;
}

rhi::BindGroupHandle PaintTextures::materialGroup(std::uint32_t material) const noexcept
{
    return material < m_composites.size() ? m_composites[material].group : rhi::BindGroupHandle{};
}

rhi::TextureHandle PaintTextures::ensureLayerTexture(core::LayerId layer_id, core::Channel channel)
{
    if (const rhi::TextureHandle existing = layerTexture(layer_id, channel); existing.valid()) {
        return existing;
    }
    if (m_document == nullptr) {
        log::error(kLogCategory, "Cannot create a layer texture without a document");
        return rhi::TextureHandle{};
    }
    const std::uint32_t size = core::textureSize(m_document->resolution());
    const std::string texture_name = std::format("Paint layer {} {} texture",
                                                 static_cast<std::uint32_t>(layer_id),
                                                 core::channelName(channel));
    LayerTexture layer;
    layer.texture = m_device->createTexture(
        rhi::TextureDesc{.width = size,
                         .height = size,
                         .format = toRhiFormat(core::channelFormat(channel)),
                         .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::ColorTarget,
                         .mipLevels = 1,
                         .name = texture_name});
    if (layer.texture.valid()) {
        const std::string group_name = std::format("Paint layer {} {} bind group",
                                                   static_cast<std::uint32_t>(layer_id),
                                                   core::channelName(channel));
        layer.group = createTextureGroup(*m_device,
                                         m_layerLayout,
                                         layer.texture,
                                         m_layerSampler,
                                         group_name);
    }
    if (!layer.texture.valid() || !layer.group.valid()) {
        log::error(kLogCategory, "Cannot create the texture of {}", texture_name);
        destroyLayerTexture(layer);
        return rhi::TextureHandle{};
    }
    m_layers.emplace(LayerKey{layer_id, channel}, layer);
    return layer.texture;
}

rhi::TextureHandle PaintTextures::layerTexture(core::LayerId layer_id,
                                               core::Channel channel) const noexcept
{
    const auto found = m_layers.find(LayerKey{layer_id, channel});
    return found != m_layers.end() ? found->second.texture : rhi::TextureHandle{};
}

void PaintTextures::markDirty(std::size_t texture_set) noexcept
{
    for (Composite& composite : m_composites) {
        if (composite.textureSet == texture_set) {
            composite.dirty = true;
        }
    }
}

void PaintTextures::markAllDirty() noexcept
{
    for (Composite& composite : m_composites) {
        composite.dirty = true;
    }
}

void PaintTextures::recordComposite(rhi::CommandList& commands)
{
    for (Composite& composite : m_composites) {
        if (!composite.dirty || !composite.texture.valid()) {
            continue;
        }
        // ベースの値で塗りつぶしてから、レイヤーを下から重ねる（ADR-039）
        if (!commands.beginRendering(
                rhi::TextureRenderDesc{.target = composite.texture,
                                       .clearColor = toColor(composite.baseColor)})) {
            continue; // 理由はログに出ている
        }
        if (composite.textureSet && m_document != nullptr) {
            drawLayers(commands, m_document->textureSets().at(*composite.textureSet));
        }
        commands.endRendering();
        commands.generateMipmaps(composite.texture);
        composite.dirty = false;
    }
}

void PaintTextures::drawLayers(rhi::CommandList& commands, const core::TextureSet& texture_set) const
{
    constexpr core::Channel kChannel = core::Channel::BaseColor;
    bool pipeline_bound = false;
    for (const core::Layer& layer : texture_set.layers) {
        if (!layer.isVisible() || !layer.isAllocated(kChannel) || !layer.isEnabled(kChannel)
            || layer.opacity() <= 0.0F) {
            continue;
        }
        const auto found = m_layers.find(LayerKey{layer.id(), kChannel});
        if (found == m_layers.end()) {
            continue; // 確保済みでも、まだテクスチャを作っていない（塗っていない）
        }
        if (!pipeline_bound) {
            commands.bindPipeline(m_pipeline);
            pipeline_bound = true;
        }
        // 重ね方は通常だけ（ほかの重ね方は #92）
        const LayerConstants constants{.opacity = glm::vec4(layer.opacity(), 0.0F, 0.0F, 0.0F)};
        commands.bindBindGroup(0, found->second.group);
        commands.pushConstants(rhi::ShaderStage::Fragment,
                               0,
                               std::as_bytes(std::span(&constants, 1)));
        commands.draw(3, 0);
    }
}

} // namespace ppa3d::render
