#include "render/SeamPadding.h"

#include "core/Log.h"
#include "render/ShaderLoading.h"
#include "rhi/CommandList.h"
#include "rhi/Device.h"
#include "rhi/InitError.h"
#include "rhi/Types.h"

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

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

/// 相対位置（x, y）を 8bit ずつで持つ（shaders/include/seam.glsl）
constexpr rhi::Format kOffsetFormat = rhi::Format::R8G8Unorm;
/// 広げる距離（テクセル）。1/16 に縮めたミップマップまで、アイランドの外の色が混ざらない
constexpr std::int32_t kPaddingTexels = 16;
/// 調べる間隔。作業用のテクスチャから始めて表と交互に描くので、奇数回なら表で終わる
constexpr std::array<std::int32_t, 5> kStrides{kPaddingTexels, 8, 4, 2, 1};
static_assert(kStrides.size() % 2 == 1, "The last step must write to the map");

constexpr rhi::Color kNoOffset{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F};

/// seam_offset.frag の push constant
struct StepConstants
{
    /// x：調べる間隔、y：広げる距離の上限（テクセル）
    glm::ivec4 values{0};
};

constexpr std::array kPushConstantRanges{
    rhi::PushConstantRange{.stages = rhi::ShaderStage::Fragment,
                           .offset = 0,
                           .size = sizeof(StepConstants)},
};
/// set 0：binding 0 に前の回の結果
constexpr std::array kLayoutEntries{
    rhi::BindGroupLayoutEntry{.binding = 0,
                              .type = rhi::BindingType::SampledTexture,
                              .stages = rhi::ShaderStage::Fragment},
};
constexpr std::array kVertexBindings{
    rhi::VertexBinding{.binding = 0, .stride = sizeof(glm::vec2)},
};
constexpr std::array kVertexAttributes{
    rhi::VertexAttribute{.location = 0,
                         .binding = 0,
                         .format = rhi::Format::R32G32Float,
                         .offset = 0},
};

[[noreturn]] void throwResourceError(std::string_view what)
{
    throw rhi::InitError(rhi::InitErrorCode::ResourceCreateFailed,
                         std::format("Failed to create {} for the seam padding", what));
}

rhi::TextureRenderDesc clearedTarget(rhi::TextureHandle texture)
{
    return rhi::TextureRenderDesc{.target = texture,
                                  .mipLevel = 0,
                                  .clearColor = kNoOffset,
                                  .depthTarget = rhi::TextureHandle{},
                                  .clearDepth = std::nullopt};
}

} // namespace

std::unique_ptr<SeamPadding> SeamPadding::create(rhi::Device& device,
                                                 const std::filesystem::path& shader_dir)
{
    auto padding = std::make_unique<SeamPadding>(Key{}, device);
    padding->createResources(shader_dir);
    return padding;
}

SeamPadding::~SeamPadding()
{
    // 使う側から順に壊す：BindGroup とテクスチャ → pipeline → layout → サンプラー → シェーダー
    clear();
    m_device->destroyPipeline(m_stepPipeline);
    m_device->destroyPipeline(m_islandPipeline);
    m_device->destroyBindGroupLayout(m_layout);
    m_device->destroySampler(m_sampler);
    m_device->destroyShader(m_stepFragmentShader);
    m_device->destroyShader(m_stepVertexShader);
    m_device->destroyShader(m_islandFragmentShader);
    m_device->destroyShader(m_islandVertexShader);
}

void SeamPadding::createResources(const std::filesystem::path& shader_dir)
{
    m_islandVertexShader = loadShaderOrThrow(*m_device, shader_dir / "uv_island.vert.spv");
    m_islandFragmentShader = loadShaderOrThrow(*m_device, shader_dir / "uv_island.frag.spv");
    m_stepVertexShader = loadShaderOrThrow(*m_device, shader_dir / "composite.vert.spv");
    m_stepFragmentShader = loadShaderOrThrow(*m_device, shader_dir / "seam_offset.frag.spv");

    m_sampler = m_device->createSampler(
        rhi::SamplerDesc{.filter = rhi::Filter::Nearest,
                         .addressMode = rhi::AddressMode::ClampToEdge,
                         .mipmaps = false,
                         .name = "Seam offset sampler"});
    if (!m_sampler.valid()) {
        throwResourceError("the sampler");
    }
    m_layout = m_device->createBindGroupLayout(kLayoutEntries, "Seam offset bind group layout");
    if (!m_layout.valid()) {
        throwResourceError("the bind group layout");
    }

    // UV 空間では表裏が決まらないので、カリングしない
    rhi::GraphicsPipelineDesc island;
    island.vertexShader = m_islandVertexShader;
    island.fragmentShader = m_islandFragmentShader;
    island.targets = rhi::RenderTargetFormats{.color = kOffsetFormat};
    island.vertexBindings = kVertexBindings;
    island.vertexAttributes = kVertexAttributes;
    island.cullMode = rhi::CullMode::None;
    island.name = "UV island pipeline";
    m_islandPipeline = m_device->createGraphicsPipeline(island);

    const std::array layouts{m_layout};
    rhi::GraphicsPipelineDesc step;
    step.vertexShader = m_stepVertexShader;
    step.fragmentShader = m_stepFragmentShader;
    step.targets = rhi::RenderTargetFormats{.color = kOffsetFormat};
    step.bindGroupLayouts = layouts;
    step.pushConstantRanges = kPushConstantRanges;
    step.name = "Seam offset pipeline";
    m_stepPipeline = m_device->createGraphicsPipeline(step);
    if (!m_islandPipeline.valid() || !m_stepPipeline.valid()) {
        throwResourceError("the pipelines");
    }
}

SeamPadding::OffsetTexture SeamPadding::createOffsetTexture(std::uint32_t size,
                                                            std::string_view name)
{
    OffsetTexture result;
    result.texture = m_device->createTexture(
        rhi::TextureDesc{.width = size,
                         .height = size,
                         .format = kOffsetFormat,
                         .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::ColorTarget,
                         .mipLevels = 1,
                         .name = name});
    if (result.texture.valid()) {
        const std::array entries{
            rhi::BindGroupEntry{.binding = 0, .texture = result.texture, .sampler = m_sampler},
        };
        const std::string group_name = std::format("{} bind group", name);
        result.group = m_device->createBindGroup(m_layout, entries, group_name);
    }
    if (!result.group.valid()) {
        log::error(kLogCategory, "Cannot create {} ({} x {})", name, size, size);
        destroyOffsetTexture(result);
        return OffsetTexture{};
    }
    return result;
}

void SeamPadding::destroyOffsetTexture(const OffsetTexture& texture) noexcept
{
    // 無効なハンドルは Device が無視する
    m_device->destroyBindGroup(texture.group);
    m_device->destroyTexture(texture.texture);
}

void SeamPadding::clear() noexcept
{
    for (const Map& map : m_maps) {
        destroyOffsetTexture(map.offsets);
    }
    m_maps.clear();
    destroyOffsetTexture(m_work);
    m_work = OffsetTexture{};
    m_pending = false;
}

bool SeamPadding::rebuild(std::span<const std::uint32_t> materials, std::uint32_t size)
{
    clear();
    if (materials.empty()) {
        return true;
    }
    m_work = createOffsetTexture(size, "Seam offset work texture");
    if (!m_work.texture.valid()) {
        return false;
    }
    m_maps.reserve(materials.size());
    for (const std::uint32_t material : materials) {
        const std::string name = std::format("Seam offset map {}", m_maps.size());
        m_maps.push_back(Map{.offsets = createOffsetTexture(size, name), .materialIndex = material});
        if (!m_maps.back().offsets.texture.valid()) {
            clear();
            return false;
        }
    }
    m_pending = true;
    return true;
}

rhi::TextureHandle SeamPadding::offsets(std::size_t texture_set) const noexcept
{
    return texture_set < m_maps.size() ? m_maps.at(texture_set).offsets.texture
                                       : rhi::TextureHandle{};
}

void SeamPadding::record(rhi::CommandList& commands, const GpuMesh& mesh)
{
    if (!m_pending) {
        return;
    }
    for (const Map& map : m_maps) {
        recordMap(commands, mesh, map);
    }
    m_pending = false;
}

void SeamPadding::recordMap(rhi::CommandList& commands, const GpuMesh& mesh, const Map& map)
{
    // アイランドの中のテクセルに印を付ける（外は 0 のまま）
    if (!commands.beginRendering(clearedTarget(m_work.texture))) {
        return; // 理由はログに出ている。表は 0（継ぎ目対策なし）のまま
    }
    commands.bindPipeline(m_islandPipeline);
    const std::array vertex_buffers{mesh.uvs};
    commands.bindVertexBuffers(0, vertex_buffers);
    commands.bindIndexBuffer(mesh.indices, rhi::IndexType::Uint32);
    for (const MeshDraw& draw : mesh.draws) {
        if (draw.materialIndex == map.materialIndex) {
            commands.drawIndexed(draw.indexCount, draw.firstIndex, 0);
        }
    }
    commands.endRendering();

    // 間隔を半分にしながら、一番近いアイランドのテクセルを外へ広げる
    const OffsetTexture* source = &m_work;
    const OffsetTexture* target = &map.offsets;
    for (const std::int32_t stride : kStrides) {
        if (!commands.beginRendering(clearedTarget(target->texture))) {
            return;
        }
        const StepConstants constants{.values = glm::ivec4(stride, kPaddingTexels, 0, 0)};
        commands.bindPipeline(m_stepPipeline);
        commands.bindBindGroup(0, source->group);
        commands.pushConstants(rhi::ShaderStage::Fragment,
                               0,
                               std::as_bytes(std::span(&constants, 1)));
        commands.draw(3, 0);
        commands.endRendering();
        std::swap(source, target);
    }
}

} // namespace ppa3d::render
