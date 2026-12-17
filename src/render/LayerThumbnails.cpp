#include "render/LayerThumbnails.h"

#include "core/Document.h"
#include "core/Image.h"
#include "core/Log.h"
#include "render/ShaderLoading.h"
#include "rhi/CommandList.h"
#include "rhi/Device.h"
#include "rhi/InitError.h"
#include "rhi/Types.h"

#include <algorithm>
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

/// サムネイルの形式（ベースカラーと同じ sRGB。読み戻した値は sRGB のまま表示に使える）
constexpr rhi::Format kThumbnailFormat = rhi::Format::R8G8B8A8Srgb;
constexpr std::size_t kThumbnailTexelBytes = 4;
/// 1 画素で読む数の 1 辺の上限（16 × 16 = 256 か所で、1 か所 2 × 2 テクセル）。
/// 2K までは 1 画素の範囲のテクセルをすべて読む。4K では半分、8K では 4 分の 1（2 × 2 ずつ間を空けて読む）
constexpr std::uint32_t kMaxTaps = 16;

/// thumbnail.frag の push constant
struct ThumbnailConstants
{
    /// x：1 辺の読む数、y：サムネイルの 1 辺
    std::array<std::int32_t, 4> counts{};
};

constexpr std::array kPushConstantRanges{
    rhi::PushConstantRange{.stages = rhi::ShaderStage::Fragment,
                           .offset = 0,
                           .size = sizeof(ThumbnailConstants)},
};
constexpr std::array kLayoutEntries{
    rhi::BindGroupLayoutEntry{.binding = 0,
                              .type = rhi::BindingType::SampledTexture,
                              .stages = rhi::ShaderStage::Fragment},
};

/// size のテクスチャを kThumbnailSize に縮めるときの、1 辺の読む数
/// （1 か所で 2 テクセルずつ読むので、縮める割合の半分。1〜kMaxTaps）
std::uint32_t tapsFor(std::uint32_t size) noexcept
{
    return std::clamp(size / kThumbnailSize / 2, std::uint32_t{1}, kMaxTaps);
}

} // namespace

std::unique_ptr<LayerThumbnails> LayerThumbnails::create(rhi::Device& device,
                                                         const std::filesystem::path& shader_dir)
{
    auto thumbnails = std::make_unique<LayerThumbnails>(device);
    thumbnails->createResources(shader_dir);
    return thumbnails;
}

LayerThumbnails::~LayerThumbnails()
{
    // 使う側から順に壊す：描く先と BindGroup → pipeline → layout → サンプラー → シェーダー
    clear();
    m_device->destroyPipeline(m_pipeline);
    m_device->destroyBindGroupLayout(m_layout);
    m_device->destroySampler(m_sampler);
    m_device->destroyShader(m_fragmentShader);
    m_device->destroyShader(m_vertexShader);
}

void LayerThumbnails::createResources(const std::filesystem::path& shader_dir)
{
    m_vertexShader = loadShaderOrThrow(*m_device, shader_dir / "composite.vert.spv");
    m_fragmentShader = loadShaderOrThrow(*m_device, shader_dir / "thumbnail.frag.spv");
    m_sampler = m_device->createSampler(
        rhi::SamplerDesc{.filter = rhi::Filter::Linear,
                         .addressMode = rhi::AddressMode::ClampToEdge,
                         .mipmaps = false,
                         .name = "Layer thumbnail sampler"});
    m_layout = m_device->createBindGroupLayout(kLayoutEntries, "Layer thumbnail bind group layout");
    const std::array layouts{m_layout};
    rhi::GraphicsPipelineDesc desc;
    desc.vertexShader = m_vertexShader;
    desc.fragmentShader = m_fragmentShader;
    desc.targets = rhi::RenderTargetFormats{.color = kThumbnailFormat};
    desc.bindGroupLayouts = layouts;
    desc.pushConstantRanges = kPushConstantRanges;
    desc.blend = rhi::BlendState::None;
    desc.name = "Layer thumbnail pipeline";
    if (m_sampler.valid() && m_layout.valid()) {
        m_pipeline = m_device->createGraphicsPipeline(desc);
    }
    if (!m_sampler.valid() || !m_layout.valid() || !m_pipeline.valid()) {
        throw rhi::InitError(rhi::InitErrorCode::ResourceCreateFailed,
                             "Failed to create the layer thumbnail resources");
    }
}

void LayerThumbnails::markDirty(core::LayerId layer)
{
    m_entries[layer].dirty = true;
}

bool LayerThumbnails::prepare(core::LayerId layer, Entry& entry, rhi::TextureHandle source)
{
    const auto layer_number = static_cast<std::uint32_t>(layer);
    if (!entry.target.valid()) {
        const std::string name = std::format("Layer {} thumbnail", layer_number);
        entry.target = m_device->createTexture(
            rhi::TextureDesc{.width = kThumbnailSize,
                             .height = kThumbnailSize,
                             .format = kThumbnailFormat,
                             // 描画の外ではシェーダーから読める状態に置く約束なので Sampled も付ける
                             .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::ColorTarget
                                      | rhi::TextureUsage::TransferSource,
                             .mipLevels = 1,
                             .name = name});
        if (!entry.target.valid()) {
            return false;
        }
    }
    if (entry.source != source) {
        m_device->destroyBindGroup(entry.group);
        const std::array entries{
            rhi::BindGroupEntry{.binding = 0, .texture = source, .sampler = m_sampler},
        };
        const std::string name = std::format("Layer {} thumbnail bind group", layer_number);
        entry.group = m_device->createBindGroup(m_layout, entries, name);
        entry.source = entry.group.valid() ? source : rhi::TextureHandle{};
    }
    return entry.group.valid();
}

void LayerThumbnails::record(rhi::CommandList& commands,
                             const ThumbnailSource& source,
                             std::uint32_t texture_size)
{
    for (auto& [layer, entry] : m_entries) {
        if (!entry.dirty || entry.readback.valid()) {
            continue; // 読んでいる途中の描く先には描かない（読み終わってから描き直す）
        }
        const rhi::TextureHandle texture = source(layer);
        if (!texture.valid()) {
            entry.dirty = false; // テクスチャが無い（塗っていない）。app は空のサムネイルを出す
            continue;
        }
        if (!prepare(layer, entry, texture)) {
            log::error(kLogCategory,
                       "Cannot create the thumbnail of layer {}",
                       static_cast<std::uint32_t>(layer));
            entry.dirty = false;
            continue;
        }
        if (!commands.beginRendering(rhi::TextureRenderDesc{.target = entry.target,
                                                            .mipLevel = 0,
                                                            .clearColor = rhi::Color{},
                                                            .depthTarget = rhi::TextureHandle{},
                                                            .clearDepth = std::nullopt})) {
            continue; // 理由はログに出ている。次のフレームでやり直す
        }
        const ThumbnailConstants constants{
            .counts = {static_cast<std::int32_t>(tapsFor(texture_size)),
                       static_cast<std::int32_t>(kThumbnailSize),
                       0,
                       0}};
        commands.bindPipeline(m_pipeline);
        commands.bindBindGroup(0, entry.group);
        commands.pushConstants(rhi::ShaderStage::Fragment,
                               0,
                               std::as_bytes(std::span(&constants, 1)));
        commands.draw(3, 0);
        commands.endRendering();
        entry.dirty = false;
        entry.drawn = true;
    }
}

ThumbnailPoll LayerThumbnails::poll()
{
    ThumbnailPoll result;
    for (auto& [layer, entry] : m_entries) {
        if (entry.drawn && !entry.readback.valid()) {
            entry.readback = m_device->beginReadback(entry.target);
            entry.drawn = false;
            if (!entry.readback.valid()) {
                log::warning(kLogCategory,
                             "Cannot read the thumbnail of layer {}",
                             static_cast<std::uint32_t>(layer));
                continue;
            }
        }
        if (entry.readback.valid()) {
            const rhi::ReadbackStatus status = m_device->readbackStatus(entry.readback);
            if (status == rhi::ReadbackStatus::Pending) {
                result.pending = true;
                continue;
            }
            if (status == rhi::ReadbackStatus::Ready) {
                LayerThumbnail thumbnail{.layer = layer,
                                         .image = core::ImageRgba8{.width = kThumbnailSize,
                                                                   .height = kThumbnailSize,
                                                                   .pixels = {}}};
                thumbnail.image.pixels.resize(std::size_t{kThumbnailSize} * kThumbnailSize
                                              * kThumbnailTexelBytes);
                if (m_device->copyReadback(entry.readback,
                                           std::as_writable_bytes(
                                               std::span(thumbnail.image.pixels)))) {
                    result.ready.push_back(std::move(thumbnail));
                }
            }
            m_device->destroyReadback(entry.readback);
            entry.readback = rhi::ReadbackHandle{};
        }
        if (entry.dirty || entry.drawn) {
            result.pending = true;
        }
    }
    return result;
}

void LayerThumbnails::destroyEntry(Entry& entry) noexcept
{
    m_device->destroyReadback(entry.readback); // 読んでいれば、GPU の完了を待つ
    m_device->destroyBindGroup(entry.group);
    m_device->destroyTexture(entry.target);
    entry = Entry{};
}

void LayerThumbnails::forget(core::LayerId layer)
{
    if (const auto found = m_entries.find(layer); found != m_entries.end()) {
        destroyEntry(found->second);
        m_entries.erase(found);
    }
}

void LayerThumbnails::clear()
{
    for (auto& [layer, entry] : m_entries) {
        destroyEntry(entry);
    }
    m_entries.clear();
}

} // namespace ppa3d::render
