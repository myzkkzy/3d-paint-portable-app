#include "render/PaintTextures.h"

#include "core/Image.h"
#include "core/LayerCommands.h"
#include "core/Log.h"
#include "core/NewDocument.h"
#include "core/SpanAt.h"
#include "core/StrokeTiles.h"
#include "render/LayerThumbnails.h"
#include "render/ShaderLoading.h"
#include "render/UndoTiles.h"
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
#include <vector>

namespace ppa3d::render {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "render";

/// 合成のテクスチャの形式（ベースカラー。ADR-012）
constexpr rhi::Format kCompositeFormat = rhi::Format::R8G8B8A8Srgb;
constexpr std::size_t kCompositeTexelBytes = 4;
/// ストロークのマスクの形式（濃さ 0〜1）
constexpr rhi::Format kMaskFormat = rhi::Format::R8Unorm;
/// メッシュが合成のテクスチャを縮めて読むときの設定（#192、ADR-052）。粗いミップマップほど、UV の継ぎ目で
/// 片側だけの平均になる幅が広がり、塗った線の縁が切れて見える。斜めの面や、UV の縦横で縮み方が違う面でも
/// 細かい段を読めるように異方性フィルタを使い、さらに 1 段細かくする
constexpr float kMeshMaxAnisotropy = 4.0F;
constexpr float kMeshMipLodBias = -1.0F;
/// 表示の合成で重ねるチャンネル（ほかのチャンネルの表示は #105・#106）
constexpr core::Channel kDisplayChannel = core::Channel::BaseColor;

/// composite.frag の push constant（レイヤーごと）
struct LayerConstants
{
    /// x：不透明度、y：UV アイランドの外側を埋めるなら 1、z：重ね方（blendCode）、
    /// w：1 なら R が値・G が不透明度の形式（valueAndAlphaCode。ADR-070）
    glm::vec4 opacity{1.0F, 1.0F, 0.0F, 0.0F};
    /// rgb：ストロークの色（リニア）、a：ストロークの不透明度（塗っていなければ 0）
    glm::vec4 stroke{0.0F};
};

constexpr std::array kPushConstantRanges{
    rhi::PushConstantRange{.stages = rhi::ShaderStage::Fragment,
                           .offset = 0,
                           .size = sizeof(LayerConstants)},
};

/// layer_merge.frag の push constant（#210）
struct MergeConstants
{
    /// x：上のレイヤーの不透明度、y：上のレイヤーの重ね方（core::BlendMode の値）、
    /// z：1 なら R が値・G が不透明度の形式（ADR-069）
    glm::vec4 settings{1.0F, 0.0F, 0.0F, 0.0F};
};

constexpr std::array kMergePushConstantRanges{
    rhi::PushConstantRange{.stages = rhi::ShaderStage::Fragment,
                           .offset = 0,
                           .size = sizeof(MergeConstants)},
};
/// メッシュの set 1：binding 0 に合成のテクスチャ
constexpr std::array kMaterialLayoutEntries{
    rhi::BindGroupLayoutEntry{.binding = 0,
                              .type = rhi::BindingType::SampledTexture,
                              .stages = rhi::ShaderStage::Fragment},
};
/// 合成の set 0：binding 0 にレイヤー、binding 1 にストロークのマスク、binding 2 に継ぎ目対策の表
constexpr std::array kLayerLayoutEntries{
    rhi::BindGroupLayoutEntry{.binding = 0,
                              .type = rhi::BindingType::SampledTexture,
                              .stages = rhi::ShaderStage::Fragment},
    rhi::BindGroupLayoutEntry{.binding = 1,
                              .type = rhi::BindingType::SampledTexture,
                              .stages = rhi::ShaderStage::Fragment},
    rhi::BindGroupLayoutEntry{.binding = 2,
                              .type = rhi::BindingType::SampledTexture,
                              .stages = rhi::ShaderStage::Fragment},
};

/// オーバーレイの set 1：binding 0 に直前までの合成結果（#92）
constexpr std::array kBlendSourceLayoutEntries{
    rhi::BindGroupLayoutEntry{.binding = 0,
                              .type = rhi::BindingType::SampledTexture,
                              .stages = rhi::ShaderStage::Fragment},
};

/// 重ね方ごとのパイプラインの混ぜ方（ADR-056）。オーバーレイは上書き（シェーダーで混ぜる）
constexpr rhi::BlendState blendStateFor(core::BlendMode mode) noexcept
{
    switch (mode) {
    case core::BlendMode::Normal:
        return rhi::BlendState::AlphaBlend;
    case core::BlendMode::Multiply:
        return rhi::BlendState::Multiply;
    case core::BlendMode::Screen:
        return rhi::BlendState::Screen;
    case core::BlendMode::Overlay:
        return rhi::BlendState::None;
    case core::BlendMode::Add:
        return rhi::BlendState::Additive;
    }
    return rhi::BlendState::AlphaBlend;
}

/// composite.frag に渡す重ね方の番号（shaders/include/composite_layer.glsl の kBlendNormal など）
constexpr float blendCode(core::BlendMode mode) noexcept
{
    constexpr float kMultiply = 1.0F;
    constexpr float kScreen = 2.0F;
    constexpr float kAdd = 3.0F;
    switch (mode) {
    case core::BlendMode::Multiply:
        return kMultiply;
    case core::BlendMode::Screen:
        return kScreen;
    case core::BlendMode::Add:
        return kAdd;
    case core::BlendMode::Normal:
    case core::BlendMode::Overlay:
        break;
    }
    return 0.0F; // 通常（オーバーレイは別のシェーダーなので使わない）
}

/// レイヤーを合成に重ねるか（見えていて、塗るチャンネルが有効で、不透明度がある）
bool drawsLayer(const core::Layer& layer, core::Channel channel) noexcept
{
    return layer.isVisible() && layer.isAllocated(channel) && layer.isEnabled(channel)
           && layer.opacity() > 0.0F;
}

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
    case core::ChannelFormat::Rg8Unorm:
        return rhi::Format::R8G8Unorm;
    case core::ChannelFormat::Rg16Unorm:
        return rhi::Format::R16G16Unorm;
    case core::ChannelFormat::Rgba8Unorm:
        return rhi::Format::R8G8B8A8Unorm;
    }
    return rhi::Format::Undefined;
}

/// R が値・G が不透明度の形式（ラフネス・メタリック・高さ。ADR-069）なら 1、RGBA なら 0（シェーダーに渡す印）
float valueAndAlphaCode(core::ChannelFormat format) noexcept
{
    return format == core::ChannelFormat::Rg8Unorm || format == core::ChannelFormat::Rg16Unorm
               ? 1.0F
               : 0.0F;
}

/// チャンネルの形式ごとに作るパイプラインの形式（core::ChannelFormat の値の順）
constexpr std::array kChannelFormats{core::ChannelFormat::Rgba8Srgb,
                                     core::ChannelFormat::Rg8Unorm,
                                     core::ChannelFormat::Rg16Unorm,
                                     core::ChannelFormat::Rgba8Unorm};
static_assert(kChannelFormats.size() == core::kChannelFormatCount);

rhi::Color toColor(const glm::vec4& value) noexcept
{
    return rhi::Color{.r = value.r, .g = value.g, .b = value.b, .a = value.a};
}

/// メッシュの set 1 の BindGroup（合成のテクスチャ）
rhi::BindGroupHandle createMaterialGroup(rhi::Device& device,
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

/// 合成の set 0 に結び付けるテクスチャ
struct LayerBinding
{
    rhi::TextureHandle layer;
    rhi::TextureHandle mask;
    rhi::TextureHandle seamOffsets;
};

/// 合成の set 0 の BindGroup
rhi::BindGroupHandle createLayerGroup(rhi::Device& device,
                                      rhi::BindGroupLayoutHandle layout,
                                      const LayerBinding& binding,
                                      rhi::SamplerHandle sampler,
                                      std::string_view name)
{
    const std::array entries{
        rhi::BindGroupEntry{.binding = 0, .texture = binding.layer, .sampler = sampler},
        rhi::BindGroupEntry{.binding = 1, .texture = binding.mask, .sampler = sampler},
        rhi::BindGroupEntry{.binding = 2, .texture = binding.seamOffsets, .sampler = sampler},
    };
    return device.createBindGroup(layout, entries, name);
}

/// tiles（core::tileRect の番号）の四角
std::vector<rhi::Rect2D> tileRects(std::span<const std::uint32_t> tiles, std::uint32_t texture_size)
{
    std::vector<rhi::Rect2D> rects;
    rects.reserve(tiles.size());
    for (const std::uint32_t tile : tiles) {
        const core::TileRect rect = core::tileRect(tile, texture_size);
        if (rect.width > 0 && rect.height > 0) {
            rects.push_back(
                rhi::Rect2D{.x = static_cast<std::int32_t>(rect.x),
                            .y = static_cast<std::int32_t>(rect.y),
                            .extent = rhi::Extent2D{.width = rect.width, .height = rect.height}});
        }
    }
    return rects;
}

/// 描画先にもでき、シェーダーから読めるテクスチャ（ミップマップなし）を作る
rhi::TextureHandle createPaintTexture(rhi::Device& device,
                                      rhi::Format format,
                                      std::uint32_t size,
                                      std::string_view name,
                                      rhi::TextureUsage extra_usage = rhi::TextureUsage::None)
{
    return device.createTexture(rhi::TextureDesc{.width = size,
                                                 .height = size,
                                                 .format = format,
                                                 .usage = rhi::TextureUsage::Sampled
                                                          | rhi::TextureUsage::ColorTarget
                                                          | extra_usage,
                                                 .mipLevels = 1,
                                                 .name = name});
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
    m_undo.reset(); // 残っている TilePixelChange は、何もしなくなる
    m_thumbnails.reset();
    m_padding.reset();
    m_device->destroyBindGroup(m_emptyLayerGroup);
    m_device->destroyTexture(m_emptyLayer);
    m_device->destroyTexture(m_emptyMask);
    for (const rhi::PipelineHandle pipeline : m_mergePipelines) {
        m_device->destroyPipeline(pipeline);
    }
    for (const rhi::PipelineHandle pipeline : m_commitPipelines) {
        m_device->destroyPipeline(pipeline);
    }
    for (const rhi::PipelineHandle pipeline : m_blendPipelines) {
        m_device->destroyPipeline(pipeline);
    }
    m_device->destroyBindGroupLayout(m_blendSourceLayout);
    m_device->destroyBindGroupLayout(m_layerLayout);
    m_device->destroyBindGroupLayout(m_materialLayout);
    m_device->destroySampler(m_layerSampler);
    m_device->destroySampler(m_clampSampler);
    m_device->destroySampler(m_repeatSampler);
    m_device->destroyShader(m_mergeShader);
    m_device->destroyShader(m_overlayShader);
    m_device->destroyShader(m_fragmentShader);
    m_device->destroyShader(m_vertexShader);
}

void PaintTextures::createResources(const std::filesystem::path& shader_dir)
{
    m_undo = std::make_shared<UndoTiles>(*m_device);
    m_undo->setSelf(m_undo);
    m_vertexShader = loadShaderOrThrow(*m_device, shader_dir / "composite.vert.spv");
    m_fragmentShader = loadShaderOrThrow(*m_device, shader_dir / "composite.frag.spv");
    m_overlayShader = loadShaderOrThrow(*m_device, shader_dir / "composite_overlay.frag.spv");
    m_mergeShader = loadShaderOrThrow(*m_device, shader_dir / "layer_merge.frag.spv");

    m_padding = SeamPadding::create(*m_device, shader_dir);
    m_thumbnails = LayerThumbnails::create(*m_device, shader_dir);

    rhi::SamplerDesc mesh_sampler{.filter = rhi::Filter::Linear,
                                  .addressMode = rhi::AddressMode::Repeat,
                                  .mipmaps = true,
                                  .maxAnisotropy = kMeshMaxAnisotropy,
                                  .mipLodBias = kMeshMipLodBias,
                                  .name = "Paint mesh repeat sampler"};
    m_repeatSampler = m_device->createSampler(mesh_sampler);
    mesh_sampler.addressMode = rhi::AddressMode::ClampToEdge;
    mesh_sampler.name = "Paint mesh clamp sampler";
    m_clampSampler = m_device->createSampler(mesh_sampler);
    m_layerSampler = m_device->createSampler(
        rhi::SamplerDesc{.filter = rhi::Filter::Nearest,
                         .addressMode = rhi::AddressMode::ClampToEdge,
                         .mipmaps = false,
                         .name = "Paint layer sampler"});
    if (!m_repeatSampler.valid() || !m_clampSampler.valid() || !m_layerSampler.valid()) {
        throwResourceError("samplers");
    }
    m_materialLayout = m_device->createBindGroupLayout(kMaterialLayoutEntries,
                                                       "Paint material bind group layout");
    m_layerLayout = m_device->createBindGroupLayout(kLayerLayoutEntries,
                                                    "Paint layer bind group layout");
    m_blendSourceLayout = m_device->createBindGroupLayout(kBlendSourceLayoutEntries,
                                                          "Paint blend source bind group layout");
    if (!m_materialLayout.valid() || !m_layerLayout.valid() || !m_blendSourceLayout.valid()) {
        throwResourceError("bind group layouts");
    }
    // 作った直後は透明な黒（0）なので、塗っていないレイヤーのマスクにそのまま使える
    m_emptyMask = createPaintTexture(*m_device, kMaskFormat, 1, "Paint empty stroke mask");
    if (!m_emptyMask.valid()) {
        throwResourceError("the empty stroke mask");
    }
    // チャンネルの無いレイヤーの代わり（作った直後は透明。結合で読む）。どの形式のチャンネルの代わりにもなる
    // （RG の形式では G が不透明度なので、RGBA の透明の G＝0 は透明になる）。継ぎ目対策の表は読まないので空のマスクを結ぶ
    const rhi::Format layer_format = toRhiFormat(core::channelFormat(kDisplayChannel));
    m_emptyLayer = createPaintTexture(*m_device, layer_format, 1, "Paint empty layer");
    if (m_emptyLayer.valid()) {
        m_emptyLayerGroup = createLayerGroup(*m_device,
                                             m_layerLayout,
                                             LayerBinding{.layer = m_emptyLayer,
                                                          .mask = m_emptyMask,
                                                          .seamOffsets = m_emptyMask},
                                             m_layerSampler,
                                             "Paint empty layer bind group");
    }
    if (!m_emptyLayer.valid() || !m_emptyLayerGroup.valid()) {
        throwResourceError("the empty layer");
    }

    const std::array layouts{m_layerLayout};
    rhi::GraphicsPipelineDesc desc;
    desc.vertexShader = m_vertexShader;
    desc.fragmentShader = m_fragmentShader;
    desc.targets = rhi::RenderTargetFormats{.color = kCompositeFormat};
    desc.bindGroupLayouts = layouts;
    desc.pushConstantRanges = kPushConstantRanges;
    // 重ね方ごとの合成（ADR-056）。オーバーレイだけは、直前までの合成結果を set 1 で読むシェーダー
    const std::array overlay_layouts{m_layerLayout, m_blendSourceLayout};
    constexpr std::array<std::string_view, core::kBlendModeCount>
        kPipelineNames{"Paint composite pipeline (normal)",
                       "Paint composite pipeline (multiply)",
                       "Paint composite pipeline (screen)",
                       "Paint composite pipeline (overlay)",
                       "Paint composite pipeline (add)"};
    for (std::size_t i = 0; i < core::kBlendModeCount; ++i) {
        const auto mode = static_cast<core::BlendMode>(i);
        const bool overlay = mode == core::BlendMode::Overlay;
        desc.fragmentShader = overlay ? m_overlayShader : m_fragmentShader;
        desc.bindGroupLayouts = overlay
                                    ? std::span<const rhi::BindGroupLayoutHandle>(overlay_layouts)
                                    : std::span<const rhi::BindGroupLayoutHandle>(layouts);
        desc.blend = blendStateFor(mode);
        desc.name = kPipelineNames.at(i);
        m_blendPipelines.at(i) = m_device->createGraphicsPipeline(desc);
    }
    // 塗り終わったときの書き込みは、レイヤーとストロークを重ねた結果で上書きする。
    // 選んだチャンネルをそれぞれ書き込むので、書き込む形式ごとにパイプラインを作る（ADR-070）
    desc.fragmentShader = m_fragmentShader;
    desc.bindGroupLayouts = layouts;
    desc.blend = rhi::BlendState::None;
    for (const core::ChannelFormat format : kChannelFormats) {
        const std::string name = std::format("Paint stroke commit pipeline ({})",
                                             static_cast<int>(format));
        desc.targets = rhi::RenderTargetFormats{.color = toRhiFormat(format)};
        desc.name = name;
        m_commitPipelines.at(static_cast<std::size_t>(format)) = m_device->createGraphicsPipeline(
            desc);
    }
    // 下との結合（#210）は、下と上のレイヤーを読み、結果を新しいレイヤーに上書きする。
    // チャンネルごとに結合するので、書き込む形式ごとにパイプラインを作る（ADR-069）
    const std::array merge_layouts{m_layerLayout, m_layerLayout};
    desc.fragmentShader = m_mergeShader;
    desc.bindGroupLayouts = merge_layouts;
    desc.pushConstantRanges = kMergePushConstantRanges;
    desc.blend = rhi::BlendState::None;
    for (const core::ChannelFormat format : kChannelFormats) {
        const std::string name = std::format("Paint layer merge pipeline ({})",
                                             static_cast<int>(format));
        desc.targets = rhi::RenderTargetFormats{.color = toRhiFormat(format)};
        desc.name = name;
        m_mergePipelines.at(static_cast<std::size_t>(format)) = m_device->createGraphicsPipeline(
            desc);
    }
    if (!std::ranges::all_of(m_blendPipelines, &rhi::PipelineHandle::valid)
        || !std::ranges::all_of(m_commitPipelines, &rhi::PipelineHandle::valid)
        || !std::ranges::all_of(m_mergePipelines, &rhi::PipelineHandle::valid)) {
        throwResourceError("the composite pipelines");
    }
}

std::optional<PaintTextures::Composite> PaintTextures::createComposite(std::uint32_t material,
                                                                       rhi::Extent2D size,
                                                                       rhi::SamplerHandle sampler)
{
    const std::string texture_name = std::format("Paint composite texture {}", material);
    Composite composite;
    composite.texture = m_device->createTexture(
        rhi::TextureDesc{.width = size.width,
                         .height = size.height,
                         .format = kCompositeFormat,
                         .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::ColorTarget
                                  | rhi::TextureUsage::TransferSource, // 書き出しで読み戻す
                         .mipLevels = rhi::mipLevelCount(size.width, size.height),
                         .name = texture_name});
    if (!composite.texture.valid()) {
        return std::nullopt;
    }
    const std::string group_name = std::format("Paint material bind group {}", material);
    composite.group = createMaterialGroup(*m_device,
                                          m_materialLayout,
                                          composite.texture,
                                          sampler,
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
    cancelCompositeRead(); // 合成のテクスチャ・レイヤーのテクスチャを読んでいるので先に
    cancelLayerRead();
    // 前のドキュメントのレイヤーへの頼みは受けない（下でレイヤーのテクスチャをすべて壊す）
    ++m_layerRequests->generation;
    m_layerRequests->layers.clear();
    m_layerRequests->operations.clear();
    m_pendingReleases.clear();
    if (m_thumbnails) {
        m_thumbnails->clear(); // レイヤーのテクスチャを指しているので先に
    }
    m_strokeTargets.clear();
    if (m_undo) {
        m_undo->clear(); // Undo のタイルは前のレイヤーのもの（履歴は app が消す）
    }
    for (const auto& [layer, group] : m_strokeGroups) {
        m_device->destroyBindGroup(group);
    }
    m_strokeGroups.clear();
    for (const rhi::TextureHandle mask : m_strokeMasks) {
        m_device->destroyTexture(mask);
    }
    m_strokeMasks.clear();
    // 書き込み用のテクスチャはドキュメントの大きさなので、ドキュメントと一緒に壊す
    for (rhi::TextureHandle& scratch : m_strokeScratch) {
        m_device->destroyTexture(scratch);
        scratch = rhi::TextureHandle{};
    }
    m_padding->clear();
    for (const Composite& composite : m_composites) {
        destroyComposite(composite);
    }
    m_composites.clear();
    m_device->destroyBindGroup(m_blendSourceGroup); // 写す先のテクスチャを指しているので先に
    m_blendSourceGroup = rhi::BindGroupHandle{};
    m_device->destroyTexture(m_blendSource);
    m_blendSource = rhi::TextureHandle{};
    for (const auto& [key, layer] : m_layers) {
        destroyLayerTexture(layer);
    }
    m_layers.clear();
}

void PaintTextures::rebuildPadding(std::uint32_t size)
{
    std::vector<std::uint32_t> materials;
    materials.reserve(m_document->textureSets().size());
    for (const core::TextureSet& texture_set : m_document->textureSets()) {
        materials.push_back(texture_set.materialIndex);
    }
    if (!m_padding->rebuild(materials, size)) {
        log::warning(kLogCategory, "Painting without seam padding"); // 塗れるので続ける
    }
}

bool PaintTextures::rebuild(std::span<const core::Material> materials,
                            const GpuMesh& mesh,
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
    if (m_document != nullptr) {
        m_strokeMasks.resize(m_document->textureSets().size());
        rebuildPadding(document_size);
    }

    bool succeeded = true;
    m_composites.reserve(materials.size());
    for (std::uint32_t material = 0; material < materials.size(); ++material) {
        // ドキュメントのテクスチャセットがあれば、その解像度で合成する
        std::optional<std::size_t> texture_set;
        if (m_document != nullptr) {
            const auto& sets = m_document->textureSets();
            for (std::size_t i = 0; i < sets.size(); ++i) {
                if (sets.at(i).materialIndex == material) {
                    texture_set = i;
                    break;
                }
            }
        }
        const std::uint32_t size = texture_set ? document_size : 1;
        const bool repeats = std::ranges::any_of(mesh.draws, [material](const MeshDraw& draw) {
            return draw.materialIndex == material && draw.repeatsTexture;
        });
        std::optional<Composite> composite = createComposite(material,
                                                             rhi::Extent2D{.width = size,
                                                                           .height = size},
                                                             repeats ? m_repeatSampler
                                                                     : m_clampSampler);
        if (!composite) {
            log::error(kLogCategory,
                       "Cannot create the {} x {} composite texture of material {}",
                       size,
                       size,
                       material);
            succeeded = false;
            composite = Composite{}; // 描かない（番号をそろえるために空で入れる）
        }
        const auto& material_color = core::spanAt(materials, material).baseColor;
        composite->baseColor = texture_set ? m_document->textureSets()
                                                 .at(*texture_set)
                                                 .baseValues.at(core::channelIndex(kDisplayChannel))
                                           : material_color;
        composite->textureSet = texture_set;
        composite->dirty = true;
        m_composites.push_back(*composite);
    }
    return succeeded;
}

rhi::BindGroupHandle PaintTextures::materialGroup(std::uint32_t material) const noexcept
{
    return material < m_composites.size() ? m_composites.at(material).group
                                          : rhi::BindGroupHandle{};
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
    return createLayerTexture(layer_id,
                              channel,
                              m_document->textureSetOf(layer_id).value_or(
                                  m_document->textureSets().size()));
}

rhi::TextureHandle PaintTextures::createLayerTexture(core::LayerId layer_id,
                                                     core::Channel channel,
                                                     std::size_t texture_set)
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
    // 塗り終わったときに書き込み用のテクスチャから写すので、写す先にもなる（作った Texture はいつも写せる）。
    // Undo のために、書き込む前のタイルをバッファに写すので、写す元にもする（ADR-053）
    layer.texture = createPaintTexture(*m_device,
                                       toRhiFormat(core::channelFormat(channel)),
                                       size,
                                       texture_name,
                                       rhi::TextureUsage::TransferSource);
    if (layer.texture.valid()) {
        const std::string group_name = std::format("Paint layer {} {} bind group",
                                                   static_cast<std::uint32_t>(layer_id),
                                                   core::channelName(channel));
        layer.group = createLayerGroup(*m_device,
                                       m_layerLayout,
                                       LayerBinding{.layer = layer.texture,
                                                    .mask = m_emptyMask,
                                                    .seamOffsets = seamOffsets(texture_set)},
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

rhi::TextureHandle PaintTextures::seamOffsets(std::size_t texture_set) const noexcept
{
    const rhi::TextureHandle offsets = m_padding->offsets(texture_set);
    return offsets.valid() ? offsets : m_emptyMask;
}

rhi::TextureHandle PaintTextures::ensureStrokeMask(std::size_t texture_set)
{
    rhi::TextureHandle& mask = m_strokeMasks.at(texture_set);
    if (mask.valid()) {
        return mask;
    }
    const std::string mask_name = std::format("Paint stroke mask {}", texture_set);
    mask = createPaintTexture(*m_device, kMaskFormat, documentTextureSize(), mask_name);
    if (!mask.valid()) {
        log::error(kLogCategory, "Cannot create the stroke mask of texture set {}", texture_set);
    }
    return mask;
}

rhi::TextureHandle PaintTextures::ensureStrokeScratch(core::ChannelFormat format)
{
    rhi::TextureHandle& scratch = m_strokeScratch.at(static_cast<std::size_t>(format));
    if (scratch.valid()) {
        return scratch;
    }
    const std::string scratch_name = std::format("Paint stroke scratch ({})",
                                                 static_cast<int>(format));
    // Undo のために、書き込んだ後のタイルをここから写す（ADR-053）
    scratch = createPaintTexture(*m_device,
                                 toRhiFormat(format),
                                 documentTextureSize(),
                                 scratch_name,
                                 rhi::TextureUsage::TransferSource);
    if (!scratch.valid()) {
        log::error(kLogCategory, "Cannot create the {}", scratch_name);
    }
    return scratch;
}

rhi::BindGroupHandle PaintTextures::ensureStrokeGroup(std::size_t texture_set,
                                                      core::LayerId layer,
                                                      core::Channel channel,
                                                      rhi::TextureHandle mask)
{
    const LayerKey key{layer, channel};
    if (const auto found = m_strokeGroups.find(key); found != m_strokeGroups.end()) {
        return found->second;
    }
    const std::string group_name = std::format("Paint stroke bind group {} {}",
                                               static_cast<std::uint32_t>(layer),
                                               core::channelName(channel));
    const rhi::BindGroupHandle group
        = createLayerGroup(*m_device,
                           m_layerLayout,
                           LayerBinding{.layer = layerTexture(layer, channel),
                                        .mask = mask,
                                        .seamOffsets = seamOffsets(texture_set)},
                           m_layerSampler,
                           group_name);
    if (group.valid()) {
        m_strokeGroups.emplace(key, group);
    }
    return group;
}

bool PaintTextures::beginStroke(std::span<const core::ChannelPaint> paints, float opacity)
{
    m_strokeTargets.clear();
    m_strokeOpacity = opacity;
    m_strokeDisplay = glm::vec4(0.0F);
    if (m_document == nullptr) {
        return false;
    }
    // 塗るのは、塗る対象のテクスチャセット（#94、ADR-065）の、塗る対象のレイヤーだけ。
    // ほかのテクスチャセットの面にブラシを当てても塗らない
    const auto& sets = m_document->textureSets();
    const std::size_t index = m_document->activeTextureSet();
    if (index >= sets.size()) {
        return false;
    }
    const core::Layer* layer = m_document->findLayer(sets.at(index).activeLayer);
    if (layer == nullptr || layer->isLocked()) {
        return false;
    }
    const rhi::TextureHandle mask = ensureStrokeMask(index);
    if (!mask.valid()) {
        return false; // 理由はログに出ている
    }
    StrokeTarget target{.textureSet = index,
                        .materialIndex = sets.at(index).materialIndex,
                        .layer = layer->id(),
                        .mask = mask,
                        .channels = {}};
    // app が確保したチャンネルだけを塗る（選んでいないチャンネルには触れない。ADR-070）
    for (const core::ChannelPaint& paint : paints) {
        if (!layer->isAllocated(paint.channel)) {
            continue;
        }
        if (!ensureStrokeScratch(core::channelFormat(paint.channel)).valid()
            || !ensureLayerTexture(layer->id(), paint.channel).valid()
            || !ensureStrokeGroup(index, layer->id(), paint.channel, mask).valid()) {
            return false; // 理由はログに出ている
        }
        target.channels.push_back(paint);
        if (paint.channel == kDisplayChannel) {
            m_strokeDisplay = glm::vec4(glm::vec3(paint.value), opacity);
        }
    }
    if (target.channels.empty()) {
        m_strokeDisplay = glm::vec4(0.0F);
        return false;
    }
    m_strokeTargets.push_back(std::move(target));
    return true;
}

void PaintTextures::recordClearMasks(rhi::CommandList& commands)
{
    for (const StrokeTarget& target : m_strokeTargets) {
        if (commands.beginRendering(
                rhi::TextureRenderDesc{.target = target.mask,
                                       .clearColor = rhi::Color{.r = 0.0F, .a = 0.0F},
                                       .depthTarget = rhi::TextureHandle{},
                                       .clearDepth = std::nullopt})) {
            commands.endRendering();
        }
    }
}

void PaintTextures::markStrokeDirty() noexcept
{
    for (const StrokeTarget& target : m_strokeTargets) {
        markDirty(target.textureSet);
    }
}

void PaintTextures::recordCommitStroke(rhi::CommandList& commands,
                                       std::span<const std::vector<std::uint32_t>> tiles)
{
    // 塗ったチャンネルごとに、レイヤーとストロークを重ねた結果を書き込み用のテクスチャに描き、
    // 変わりうるタイルだけをレイヤーに写す（レイヤーを読みながら同じレイヤーには描けないため）。
    // 写す前と後のタイルを Undo のために残す（ADR-053）。どのチャンネルのタイルも、1 回のストロークの変化にまとめる
    for (std::size_t i = 0; i < m_strokeTargets.size(); ++i) {
        const StrokeTarget& target = m_strokeTargets.at(i);
        markDirty(target.textureSet); // 塗っている間のマスクの表示を消す
        const std::span<const std::uint32_t> target_tiles = i < tiles.size()
                                                                ? std::span(core::spanAt(tiles, i))
                                                                : std::span<const std::uint32_t>{};
        if (target_tiles.empty()) {
            continue; // どのタイルも変わらない
        }
        for (const core::ChannelPaint& paint : target.channels) {
            recordCommitChannel(commands, target, paint, target_tiles);
        }
        m_thumbnails->markDirty(target.layer);
    }
    m_undo->finishStroke();
    m_strokeTargets.clear();
    m_strokeDisplay = glm::vec4(0.0F);
}

void PaintTextures::recordCommitChannel(rhi::CommandList& commands,
                                        const StrokeTarget& target,
                                        const core::ChannelPaint& paint,
                                        std::span<const std::uint32_t> tiles)
{
    const std::uint32_t size = documentTextureSize();
    const core::ChannelFormat format = core::channelFormat(paint.channel);
    const auto format_index = static_cast<std::size_t>(format);
    const rhi::TextureHandle scratch = m_strokeScratch.at(format_index);
    const rhi::TextureHandle layer = layerTexture(target.layer, paint.channel);
    const auto group = m_strokeGroups.find(LayerKey{target.layer, paint.channel});
    if (!scratch.valid() || !layer.valid() || group == m_strokeGroups.end()
        || !commands.beginRendering(rhi::TextureRenderDesc{.target = scratch,
                                                           .clearColor = rhi::Color{},
                                                           .depthTarget = rhi::TextureHandle{},
                                                           .clearDepth = std::nullopt})) {
        return;
    }
    // UV アイランドの外側は埋めない（レイヤーには塗った所だけを残す）
    const LayerConstants constants{.opacity = glm::vec4(1.0F, 0.0F, 0.0F, valueAndAlphaCode(format)),
                                   .stroke = glm::vec4(glm::vec3(paint.value), m_strokeOpacity)};
    commands.bindPipeline(m_commitPipelines.at(format_index));
    commands.bindBindGroup(0, group->second);
    commands.pushConstants(rhi::ShaderStage::Fragment, 0, std::as_bytes(std::span(&constants, 1)));
    commands.draw(3, 0);
    commands.endRendering();

    const std::vector<rhi::Rect2D> rects = tileRects(tiles, size);
    // 書き込む前のタイルを残す（残せなくても、塗るのは続ける。そのストロークは取り消せない）
    const std::optional<std::size_t> slot = m_undo->recordBefore(commands,
                                                                 target.textureSet,
                                                                 target.layer,
                                                                 paint.channel,
                                                                 layer,
                                                                 size,
                                                                 tiles);
    commands.copyTexture(
        rhi::TextureCopy{.source = scratch, .destination = layer, .regions = rects});
    if (slot) {
        m_undo->recordAfter(commands, *slot, scratch);
    }
}

void PaintTextures::beginFrame()
{
    ++m_frame;
    m_undo->beginFrame();
    releaseLayers();
}

core::LayerReleaser PaintTextures::layerReleaser() const
{
    return [requests = std::weak_ptr<LayerRequests>(m_layerRequests),
            generation = m_layerRequests->generation](core::LayerId layer_id) {
        const std::shared_ptr<LayerRequests> shared = requests.lock();
        if (shared && shared->generation == generation) {
            shared->layers.push_back(layer_id);
        }
    };
}

core::LayerPixelWriter PaintTextures::layerPixelWriter() const
{
    // 頼まれたときに残っている取り消しのタイルの頼みの数を覚え、それより後に記録する（ADR-064）
    const auto requests = std::weak_ptr<LayerRequests>(m_layerRequests);
    const auto undo = std::weak_ptr<UndoTiles>(m_undo);
    const std::uint64_t generation = m_layerRequests->generation;
    const auto push = [requests, undo, generation](LayerOperation operation) {
        const std::shared_ptr<LayerRequests> shared = requests.lock();
        const std::shared_ptr<UndoTiles> tiles = undo.lock();
        if (!shared || !tiles || shared->generation != generation) {
            return;
        }
        operation.undoRequestsBefore = tiles->requestCount();
        shared->operations.push_back(operation);
    };
    return core::LayerPixelWriter{
        .copy =
            [push](std::size_t texture_set, core::LayerId source, core::LayerId target) {
                push(LayerOperation{.kind = LayerOperation::Kind::Copy,
                                    .textureSet = texture_set,
                                    .source = source,
                                    .upper = {},
                                    .target = target,
                                    .upperOpacity = 1.0F,
                                    .upperBlendMode = core::BlendMode::Normal,
                                    .undoRequestsBefore = 0});
            },
        .merge =
            [push](const core::LayerMerge& merge) {
                push(LayerOperation{.kind = LayerOperation::Kind::Merge,
                                    .textureSet = merge.textureSet,
                                    .source = merge.lower,
                                    .upper = merge.upper,
                                    .target = merge.target,
                                    .upperOpacity = merge.upperOpacity,
                                    .upperBlendMode = merge.upperBlendMode,
                                    .undoRequestsBefore = 0});
            }};
}

void PaintTextures::releaseLayers()
{
    for (const core::LayerId layer_id : std::exchange(m_layerRequests->layers, {})) {
        m_pendingReleases.push_back(PendingRelease{.layer = layer_id, .frame = m_frame});
    }
    // 頼まれたのはレイヤーをドキュメントから外した後なので、このフレームから合成には使わない。
    // 前のフレームがまだ読んでいるかもしれないので、kFramesInFlight フレーム待つ
    std::erase_if(m_pendingReleases, [this](const PendingRelease& pending) {
        if (pending.frame + rhi::kFramesInFlight > m_frame) {
            return false;
        }
        destroyLayer(pending.layer);
        return true;
    });
}

void PaintTextures::destroyLayer(core::LayerId layer_id)
{
    // テクスチャを指す BindGroup から先に壊す
    m_thumbnails->forget(layer_id);
    std::erase_if(m_strokeGroups, [this, layer_id](const auto& entry) {
        if (entry.first.first != layer_id) {
            return false;
        }
        m_device->destroyBindGroup(entry.second);
        return true;
    });
    if (m_layerRead.valid() && m_layerReadKey.first == layer_id) {
        cancelLayerRead(); // 読んでいるテクスチャを壊すので先に
    }
    std::size_t destroyed = 0;
    for (auto it = m_layers.begin(); it != m_layers.end();) {
        if (it->first.first == layer_id) {
            destroyLayerTexture(it->second);
            it = m_layers.erase(it);
            ++destroyed;
        } else {
            ++it;
        }
    }
    log::debug(kLogCategory,
               "Released {} textures of removed layer {}",
               destroyed,
               static_cast<std::uint32_t>(layer_id));
}

void PaintTextures::recordUndoRequests(rhi::CommandList& commands)
{
    const auto lookup = [this](core::LayerId layer, core::Channel channel) {
        return layerTexture(layer, channel);
    };
    const auto mark = [this](std::size_t texture_set, core::LayerId layer) {
        markDirty(texture_set);
        m_thumbnails->markDirty(layer);
    };
    // レイヤーの複製・結合は、それより前に頼まれた取り消しのタイルの写しの後に記録する（ADR-064）
    std::size_t recorded = 0;
    for (const LayerOperation& operation : std::exchange(m_layerRequests->operations, {})) {
        if (operation.undoRequestsBefore > recorded) {
            m_undo->recordRequests(commands, lookup, mark, operation.undoRequestsBefore - recorded);
            recorded = operation.undoRequestsBefore;
        }
        recordLayerOperation(commands, operation);
    }
    if (m_undo->hasRequests()) {
        m_undo->recordRequests(commands, lookup, mark);
    }
}

void PaintTextures::recordLayerOperation(rhi::CommandList& commands, const LayerOperation& operation)
{
    if (operation.kind == LayerOperation::Kind::Copy) {
        recordCopy(commands, operation);
    } else {
        recordMerge(commands, operation);
    }
    markDirty(operation.textureSet);
    m_thumbnails->markDirty(operation.target);
}

void PaintTextures::recordCopy(rhi::CommandList& commands, const LayerOperation& operation)
{
    const std::uint32_t size = documentTextureSize();
    const std::array regions{
        rhi::Rect2D{.x = 0, .y = 0, .extent = rhi::Extent2D{.width = size, .height = size}}};
    for (const core::Channel channel : core::kChannels) {
        const rhi::TextureHandle source = layerTexture(operation.source, channel);
        if (!source.valid()) {
            continue; // 確保していないチャンネル
        }
        const rhi::TextureHandle target = createLayerTexture(operation.target,
                                                             channel,
                                                             operation.textureSet);
        if (!target.valid()) {
            log::error(kLogCategory,
                       "Cannot duplicate the {} texture of layer {}",
                       core::channelName(channel),
                       static_cast<std::uint32_t>(operation.source));
            continue;
        }
        commands.copyTexture(
            rhi::TextureCopy{.source = source, .destination = target, .regions = regions});
    }
}

void PaintTextures::recordMerge(rhi::CommandList& commands, const LayerOperation& operation)
{
    // どちらかのレイヤーが持つチャンネルを、チャンネルごとに結合する（ADR-069）
    for (const core::Channel channel : core::kChannels) {
        const auto source = m_layers.find(LayerKey{operation.source, channel});
        const auto upper = m_layers.find(LayerKey{operation.upper, channel});
        if (source == m_layers.end() && upper == m_layers.end()) {
            continue;
        }
        const rhi::TextureHandle target = createLayerTexture(operation.target,
                                                             channel,
                                                             operation.textureSet);
        if (!target.valid()) {
            log::error(kLogCategory,
                       "Cannot merge the {} of layer {} into layer {}",
                       core::channelName(channel),
                       static_cast<std::uint32_t>(operation.upper),
                       static_cast<std::uint32_t>(operation.source));
            continue;
        }
        if (!commands.beginRendering(rhi::TextureRenderDesc{.target = target,
                                                            .clearColor = rhi::Color{},
                                                            .depthTarget = rhi::TextureHandle{},
                                                            .clearDepth = std::nullopt})) {
            continue;
        }
        const core::ChannelFormat format = core::channelFormat(channel);
        const bool value_and_alpha = format == core::ChannelFormat::Rg8Unorm
                                     || format == core::ChannelFormat::Rg16Unorm;
        // 法線は今は「通常」で重ねる（#109 で法線用の式にする。ADR-013）
        const core::BlendMode mode = channel == core::Channel::Normal ? core::BlendMode::Normal
                                                                      : operation.upperBlendMode;
        const MergeConstants constants{.settings = glm::vec4(operation.upperOpacity,
                                                             static_cast<float>(mode),
                                                             value_and_alpha ? 1.0F : 0.0F,
                                                             0.0F)};
        // チャンネルの無いレイヤーは、透明として読む
        commands.bindPipeline(m_mergePipelines.at(static_cast<std::size_t>(format)));
        commands.bindBindGroup(0,
                               source != m_layers.end() ? source->second.group : m_emptyLayerGroup);
        commands.bindBindGroup(1, upper != m_layers.end() ? upper->second.group : m_emptyLayerGroup);
        commands.pushConstants(rhi::ShaderStage::Fragment,
                               0,
                               std::as_bytes(std::span(&constants, 1)));
        commands.draw(3, 0);
        commands.endRendering();
    }
}

std::vector<std::unique_ptr<core::PixelChange>> PaintTextures::takeStrokeChanges()
{
    return m_undo->takeChanges();
}

std::uint32_t PaintTextures::documentTextureSize() const noexcept
{
    return m_document != nullptr ? core::textureSize(m_document->resolution()) : 0;
}

void PaintTextures::recordComposite(rhi::CommandList& commands, const GpuMesh& mesh)
{
    m_padding->record(commands, mesh);
    for (Composite& composite : m_composites) {
        if (!composite.dirty || !composite.texture.valid()) {
            continue;
        }
        const bool has_layers = composite.textureSet && m_document != nullptr;
        if (has_layers) {
            static_cast<void>(ensureBlendSource(*composite.textureSet)); // 作れなければ飛ばす
        }
        // ベースの値で塗りつぶしてから、レイヤーを下から重ねる（ADR-039）
        if (!commands.beginRendering(
                rhi::TextureRenderDesc{.target = composite.texture,
                                       .clearColor = toColor(composite.baseColor),
                                       .depthTarget = rhi::TextureHandle{},
                                       .clearDepth = std::nullopt})) {
            continue; // 理由はログに出ている
        }
        if (!has_layers || drawLayers(commands, *composite.textureSet, composite.texture)) {
            commands.endRendering();
        }
        commands.generateMipmaps(composite.texture);
        composite.dirty = false;
    }
    if (m_document != nullptr) {
        m_thumbnails->record(
            commands,
            [this](core::LayerId layer) { return layerTexture(layer, kDisplayChannel); },
            documentTextureSize());
    }
}

void PaintTextures::markThumbnailDirty(core::LayerId layer_id)
{
    m_thumbnails->markDirty(layer_id);
}

ThumbnailPoll PaintTextures::pollThumbnails()
{
    return m_thumbnails->poll();
}

CompositeRead PaintTextures::pollComposite(std::size_t texture_set)
{
    if (m_compositeRead.valid() && m_compositeReadSet != texture_set) {
        cancelCompositeRead();
    }
    if (!m_compositeRead.valid()) {
        const auto found = std::ranges::find_if(m_composites, [texture_set](const Composite& entry) {
            return entry.textureSet == texture_set;
        });
        if (m_document == nullptr || found == m_composites.end() || !found->texture.valid()) {
            log::error(kLogCategory, "Texture set {} has no composite to read", texture_set);
            return CompositeRead{.status = rhi::ReadbackStatus::Failed, .image = {}};
        }
        if (found->dirty) {
            return CompositeRead{}; // 次のフレームの合成を待つ
        }
        m_compositeRead = m_device->beginReadback(found->texture);
        m_compositeReadSet = texture_set;
        return CompositeRead{.status = m_compositeRead.valid() ? rhi::ReadbackStatus::Pending
                                                               : rhi::ReadbackStatus::Failed,
                             .image = {}};
    }

    CompositeRead read{.status = m_device->readbackStatus(m_compositeRead), .image = {}};
    if (read.status == rhi::ReadbackStatus::Pending) {
        return read;
    }
    if (read.status == rhi::ReadbackStatus::Ready) {
        const std::uint32_t size = core::textureSize(m_document->resolution());
        read.image.width = size;
        read.image.height = size;
        read.image.pixels.resize(std::size_t{size} * size * kCompositeTexelBytes);
        if (!m_device->copyReadback(m_compositeRead,
                                    std::as_writable_bytes(std::span(read.image.pixels)))) {
            read = CompositeRead{.status = rhi::ReadbackStatus::Failed, .image = {}};
        }
    }
    cancelCompositeRead(); // 読み終わった
    return read;
}

void PaintTextures::cancelCompositeRead() noexcept
{
    m_device->destroyReadback(m_compositeRead); // 無効なハンドルは Device が無視する
    m_compositeRead = rhi::ReadbackHandle{};
}

bool PaintTextures::uploadLayer(core::LayerId layer_id,
                                core::Channel channel,
                                const core::TextureImage& image)
{
    const std::optional<std::size_t> texture_set = m_document != nullptr
                                                       ? m_document->textureSetOf(layer_id)
                                                       : std::nullopt;
    const std::uint32_t size = documentTextureSize();
    const core::ChannelFormat format = core::channelFormat(channel);
    const std::size_t bytes = std::size_t{size} * size * core::bytesPerTexel(format);
    if (!texture_set || image.format != format || image.width != size || image.height != size
        || image.pixels.size() != bytes) {
        log::error(kLogCategory,
                   "Cannot upload layer {} {}: the layer or the image does not match the document",
                   static_cast<std::uint32_t>(layer_id),
                   core::channelName(channel));
        return false;
    }
    const rhi::TextureHandle texture = ensureLayerTexture(layer_id, channel);
    if (!texture.valid()
        || !m_device->uploadTexture(texture, std::as_bytes(std::span(image.pixels)))) {
        log::error(kLogCategory,
                   "Cannot upload layer {} {}",
                   static_cast<std::uint32_t>(layer_id),
                   core::channelName(channel));
        return false;
    }
    markDirty(*texture_set);
    markThumbnailDirty(layer_id);
    return true;
}

LayerRead PaintTextures::pollLayer(core::LayerId layer_id, core::Channel channel)
{
    const LayerKey key{layer_id, channel};
    if (m_layerRead.valid() && m_layerReadKey != key) {
        cancelLayerRead();
    }
    if (!m_layerRead.valid()) {
        // 塗り終わったストロークは、次のフレームでレイヤーに写して合成し直す。それが済むまで待つ
        const bool pending = isStroking() || hasLayerOperations()
                             || std::ranges::any_of(m_composites, [](const Composite& entry) {
                                    return entry.dirty && entry.texture.valid(); // 合成するもの
                                });
        if (pending) {
            return LayerRead{};
        }
        const auto found = m_layers.find(key);
        if (m_document == nullptr || found == m_layers.end() || !found->second.texture.valid()) {
            log::error(kLogCategory,
                       "Layer {} has no {} texture to read",
                       static_cast<std::uint32_t>(layer_id),
                       core::channelName(channel));
            return LayerRead{.status = rhi::ReadbackStatus::Failed, .image = {}};
        }
        m_layerRead = m_device->beginReadback(found->second.texture);
        m_layerReadKey = key;
        return LayerRead{.status = m_layerRead.valid() ? rhi::ReadbackStatus::Pending
                                                       : rhi::ReadbackStatus::Failed,
                         .image = {}};
    }

    LayerRead read{.status = m_device->readbackStatus(m_layerRead), .image = {}};
    if (read.status == rhi::ReadbackStatus::Pending) {
        return read;
    }
    if (read.status == rhi::ReadbackStatus::Ready) {
        const core::ChannelFormat format = core::channelFormat(channel);
        const std::uint32_t size = core::textureSize(m_document->resolution());
        read.image.format = format;
        read.image.width = size;
        read.image.height = size;
        read.image.pixels.resize(std::size_t{size} * size * core::bytesPerTexel(format));
        if (!m_device->copyReadback(m_layerRead,
                                    std::as_writable_bytes(std::span(read.image.pixels)))) {
            read = LayerRead{.status = rhi::ReadbackStatus::Failed, .image = {}};
        }
    }
    cancelLayerRead(); // 読み終わった
    return read;
}

void PaintTextures::cancelLayerRead() noexcept
{
    m_device->destroyReadback(m_layerRead);
    m_layerRead = rhi::ReadbackHandle{};
}

rhi::BindGroupHandle PaintTextures::layerGroup(std::size_t texture_set, core::LayerId layer) const
{
    for (const StrokeTarget& target : m_strokeTargets) {
        // マスクを重ねて表示するのは、ベースカラーを塗っているときだけ
        if (target.textureSet == texture_set && target.layer == layer
            && std::ranges::any_of(target.channels, [](const core::ChannelPaint& paint) {
                   return paint.channel == kDisplayChannel;
               })) {
            const auto found = m_strokeGroups.find(LayerKey{layer, kDisplayChannel});
            return found != m_strokeGroups.end() ? found->second : rhi::BindGroupHandle{};
        }
    }
    const auto found = m_layers.find(LayerKey{layer, kDisplayChannel});
    return found != m_layers.end() ? found->second.group : rhi::BindGroupHandle{};
}

bool PaintTextures::ensureBlendSource(std::size_t texture_set)
{
    const auto& layers = m_document->textureSets().at(texture_set).layers;
    const bool needed = std::ranges::any_of(layers, [](const core::Layer& layer) {
        return layer.blendMode() == core::BlendMode::Overlay && drawsLayer(layer, kDisplayChannel);
    });
    if (!needed || m_blendSourceGroup.valid()) {
        return true;
    }
    // テクスチャセットの間で 1 枚を使い回す（どれもドキュメントの大きさ）
    m_blendSource = createPaintTexture(*m_device,
                                       kCompositeFormat,
                                       documentTextureSize(),
                                       "Paint blend source"); // 写す先には自動でなる
    if (m_blendSource.valid()) {
        const std::array entries{
            rhi::BindGroupEntry{.binding = 0, .texture = m_blendSource, .sampler = m_layerSampler},
        };
        m_blendSourceGroup = m_device->createBindGroup(m_blendSourceLayout,
                                                       entries,
                                                       "Paint blend source bind group");
    }
    if (!m_blendSourceGroup.valid()) {
        log::error(kLogCategory, "Cannot create the blend source texture for overlay layers");
        m_device->destroyTexture(m_blendSource);
        m_blendSource = rhi::TextureHandle{};
        return false;
    }
    return true;
}

bool PaintTextures::drawLayers(rhi::CommandList& commands,
                               std::size_t texture_set,
                               rhi::TextureHandle composite) const
{
    std::optional<core::BlendMode> bound_mode;
    for (const core::Layer& layer : m_document->textureSets().at(texture_set).layers) {
        if (!drawsLayer(layer, kDisplayChannel)) {
            continue;
        }
        const rhi::BindGroupHandle group = layerGroup(texture_set, layer.id());
        if (!group.valid()) {
            continue; // 確保済みでも、まだテクスチャを作っていない（塗っていない）
        }
        const core::BlendMode mode = layer.blendMode();
        if (mode == core::BlendMode::Overlay) {
            if (!m_blendSourceGroup.valid()) {
                continue; // 写す先を作れなかった（ログに出ている）
            }
            // 描画を区切って直前までの合成結果を写し、それを読みながら上書きで描く（ADR-056）
            commands.endRendering();
            commands.copyTexture(
                rhi::TextureCopy{.source = composite, .destination = m_blendSource, .regions = {}});
            if (!commands.beginRendering(rhi::TextureRenderDesc{.target = composite,
                                                                .clearColor = std::nullopt,
                                                                .depthTarget = rhi::TextureHandle{},
                                                                .clearDepth = std::nullopt})) {
                return false; // 理由はログに出ている
            }
            bound_mode.reset();
        }
        if (bound_mode != mode) {
            commands.bindPipeline(m_blendPipelines.at(static_cast<std::size_t>(mode)));
            bound_mode = mode;
            if (mode == core::BlendMode::Overlay) {
                commands.bindBindGroup(1, m_blendSourceGroup);
            }
        }
        // 塗っている最中のレイヤーなら、マスクでストロークの色を重ねる（それ以外はマスクが 0）
        const LayerConstants constants{.opacity = glm::vec4(layer.opacity(),
                                                            1.0F,
                                                            blendCode(mode),
                                                            0.0F),
                                       .stroke = m_strokeDisplay};
        commands.bindBindGroup(0, group);
        commands.pushConstants(rhi::ShaderStage::Fragment,
                               0,
                               std::as_bytes(std::span(&constants, 1)));
        commands.draw(3, 0);
    }
    return true;
}

} // namespace ppa3d::render
