#include "render/StrokePainter.h"

#include "core/Camera.h"
#include "core/Log.h"
#include "render/ShaderLoading.h"
#include "rhi/CommandList.h"
#include "rhi/Device.h"
#include "rhi/InitError.h"

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace ppa3d::render {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "render";

/// ストロークのマスクの形式（PaintTextures と同じ）
constexpr rhi::Format kMaskFormat = rhi::Format::R8Unorm;
/// 深度の比べ方の余裕（距離の割合）。見えている面より 1% 奥までは同じ面とみなす。
/// 深度の 1 画素の中でも面の傾きで深度が変わるので、少し余裕が要る（ADR-009）
constexpr float kDepthTolerance = 0.01F;

/// 1 つのバッファに入れるスタンプの数（paint.frag の stamps と同じ）
constexpr std::size_t kStampsPerPage = 1024;
constexpr std::size_t kStampPageBytes = kStampsPerPage * sizeof(glm::vec4);
/// Vulkan がどの GPU でも保証する UBO の大きさ（maxUniformBufferRange の最小値）
constexpr std::size_t kGuaranteedUniformBytes = 16384;
static_assert(kStampPageBytes <= kGuaranteedUniformBytes,
              "Vulkan guarantees only 16384 bytes of a uniform buffer");
/// まとめて 1 回で描くスタンプの数。多いほどモデルを描く回数が減るが、囲む四角が広がり、
/// テクセルごとに調べる円も増える（ADR-050）
constexpr std::size_t kStampsPerBatch = 32;
static_assert(kStampsPerPage % kStampsPerBatch == 0, "A batch must not cross pages");

/// depth.vert の push constant
struct DepthConstants
{
    glm::mat4 viewProjection{1.0F};
};

/// paint.vert と paint.frag の push constant（まとめて塗るスタンプごと）
struct StampConstants
{
    glm::mat4 viewProjection{1.0F};
    /// xyz：カメラの位置、w：硬さ
    glm::vec4 cameraPosition{0.0F};
    /// xy：深度の大きさ（物理ピクセル）、z：深度の比べ方の余裕
    glm::vec4 view{0.0F};
    /// スタンプを囲む四角（NDC）。xy：左上、zw：右下
    glm::vec4 bounds{0.0F};
    /// 最初のスタンプの番号と個数
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};
/// Vulkan がどの GPU でも保証する push constant の大きさ（maxPushConstantsSize の最小値）
constexpr std::size_t kGuaranteedPushConstantBytes = 128;
static_assert(sizeof(StampConstants) <= kGuaranteedPushConstantBytes,
              "Vulkan guarantees only 128 bytes of push constants");

constexpr std::array kDepthPushConstants{
    rhi::PushConstantRange{.stages = rhi::ShaderStage::Vertex,
                           .offset = 0,
                           .size = sizeof(DepthConstants)},
};
constexpr rhi::ShaderStage kPaintStages = rhi::ShaderStage::Vertex | rhi::ShaderStage::Fragment;
constexpr std::array kPaintPushConstants{
    rhi::PushConstantRange{.stages = kPaintStages, .offset = 0, .size = sizeof(StampConstants)},
};
/// 投影スタンプの set 0：binding 0 にカメラから見た深度
constexpr std::array kDepthLayoutEntries{
    rhi::BindGroupLayoutEntry{.binding = 0,
                              .type = rhi::BindingType::SampledTexture,
                              .stages = rhi::ShaderStage::Fragment},
};

/// 投影スタンプの set 1：binding 0 にスタンプ
constexpr std::array kStampLayoutEntries{
    rhi::BindGroupLayoutEntry{.binding = 0,
                              .type = rhi::BindingType::UniformBuffer,
                              .stages = rhi::ShaderStage::Fragment},
};

/// 深度パスは位置だけ、投影スタンプは位置・法線・UV を使う（MeshRenderer と同じ並び）
constexpr std::array kDepthVertexBindings{
    rhi::VertexBinding{.binding = 0, .stride = sizeof(glm::vec3)},
};
constexpr std::array kDepthVertexAttributes{
    rhi::VertexAttribute{.location = 0,
                         .binding = 0,
                         .format = rhi::Format::R32G32B32Float,
                         .offset = 0},
};
constexpr std::array kPaintVertexBindings{
    rhi::VertexBinding{.binding = 0, .stride = sizeof(glm::vec3)},
    rhi::VertexBinding{.binding = 1, .stride = sizeof(glm::vec3)},
    rhi::VertexBinding{.binding = 2, .stride = sizeof(glm::vec2)},
};
constexpr std::array kPaintVertexAttributes{
    rhi::VertexAttribute{.location = 0,
                         .binding = 0,
                         .format = rhi::Format::R32G32B32Float,
                         .offset = 0},
    rhi::VertexAttribute{.location = 1,
                         .binding = 1,
                         .format = rhi::Format::R32G32B32Float,
                         .offset = 0},
    rhi::VertexAttribute{.location = 2,
                         .binding = 2,
                         .format = rhi::Format::R32G32Float,
                         .offset = 0},
};

[[noreturn]] void throwResourceError(std::string_view what)
{
    throw rhi::InitError(rhi::InitErrorCode::ResourceCreateFailed,
                         std::format("Failed to create {} for the stroke painter", what));
}

/// 大きさ size の画面のピクセルを NDC（−1〜1）にする（paint.frag の pixel の逆）
glm::vec2 toNdc(const glm::vec2& pixel, const glm::vec2& size)
{
    constexpr float kNdcSize = 2.0F;
    return (pixel / size * kNdcSize) - 1.0F;
}

glm::mat4 viewProjection(const StrokeView& view)
{
    const float aspect = static_cast<float>(view.extent.width)
                         / static_cast<float>(view.extent.height);
    return core::viewProjectionMatrix(view.camera, aspect);
}

} // namespace

std::unique_ptr<StrokePainter> StrokePainter::create(rhi::Device& device,
                                                     const std::filesystem::path& shader_dir)
{
    auto painter = std::make_unique<StrokePainter>(Key{}, device);
    painter->createResources(shader_dir);
    return painter;
}

StrokePainter::~StrokePainter()
{
    // 使う側から順に壊す：BindGroup とテクスチャ → pipeline → layout → サンプラー → シェーダー
    destroyDepthTexture();
    for (const std::vector<StampPage>& pages : m_stampPages) {
        for (const StampPage& page : pages) {
            m_device->destroyBindGroup(page.group);
            m_device->destroyBuffer(page.buffer);
        }
    }
    m_device->destroyPipeline(m_paintPipeline);
    m_device->destroyPipeline(m_depthPipeline);
    m_device->destroyBindGroupLayout(m_stampLayout);
    m_device->destroyBindGroupLayout(m_depthLayout);
    m_device->destroySampler(m_depthSampler);
    m_device->destroyShader(m_paintFragmentShader);
    m_device->destroyShader(m_paintVertexShader);
    m_device->destroyShader(m_depthFragmentShader);
    m_device->destroyShader(m_depthVertexShader);
}

void StrokePainter::createResources(const std::filesystem::path& shader_dir)
{
    m_depthVertexShader = loadShaderOrThrow(*m_device, shader_dir / "depth.vert.spv");
    m_depthFragmentShader = loadShaderOrThrow(*m_device, shader_dir / "depth.frag.spv");
    m_paintVertexShader = loadShaderOrThrow(*m_device, shader_dir / "paint.vert.spv");
    m_paintFragmentShader = loadShaderOrThrow(*m_device, shader_dir / "paint.frag.spv");

    m_depthSampler = m_device->createSampler(
        rhi::SamplerDesc{.filter = rhi::Filter::Nearest,
                         .addressMode = rhi::AddressMode::ClampToEdge,
                         .mipmaps = false,
                         .name = "Stroke depth sampler"});
    if (!m_depthSampler.valid()) {
        throwResourceError("the depth sampler");
    }
    m_depthLayout = m_device->createBindGroupLayout(kDepthLayoutEntries,
                                                    "Stroke depth bind group layout");
    if (!m_depthLayout.valid()) {
        throwResourceError("the depth bind group layout");
    }
    m_stampLayout = m_device->createBindGroupLayout(kStampLayoutEntries,
                                                    "Stroke stamp bind group layout");
    if (!m_stampLayout.valid()) {
        throwResourceError("the stamp bind group layout");
    }
    // 普段のストロークで足りる分は、始めに作っておく
    for (std::vector<StampPage>& pages : m_stampPages) {
        if (!addStampPage(pages)) {
            throwResourceError("the stamp buffers");
        }
    }

    // 深度パス：画面に描くときと同じく、裏向きの面は描かない
    rhi::GraphicsPipelineDesc depth;
    depth.vertexShader = m_depthVertexShader;
    depth.fragmentShader = m_depthFragmentShader;
    depth.targets = rhi::RenderTargetFormats{.color = rhi::Format::Undefined,
                                             .depth = m_device->depthTextureFormat()};
    depth.depthTest = true;
    depth.vertexBindings = kDepthVertexBindings;
    depth.vertexAttributes = kDepthVertexAttributes;
    depth.pushConstantRanges = kDepthPushConstants;
    depth.cullMode = rhi::CullMode::Back;
    depth.name = "Stroke depth pipeline";
    m_depthPipeline = m_device->createGraphicsPipeline(depth);

    // 投影スタンプ：UV 空間では表裏が決まらないので、カリングしない（裏向きはシェーダーで捨てる）
    const std::array layouts{m_depthLayout, m_stampLayout};
    rhi::GraphicsPipelineDesc paint;
    paint.vertexShader = m_paintVertexShader;
    paint.fragmentShader = m_paintFragmentShader;
    paint.targets = rhi::RenderTargetFormats{.color = kMaskFormat};
    paint.vertexBindings = kPaintVertexBindings;
    paint.vertexAttributes = kPaintVertexAttributes;
    paint.bindGroupLayouts = layouts;
    paint.pushConstantRanges = kPaintPushConstants;
    paint.cullMode = rhi::CullMode::None;
    paint.blend = rhi::BlendState::Max;
    paint.name = "Stroke paint pipeline";
    m_paintPipeline = m_device->createGraphicsPipeline(paint);
    if (!m_depthPipeline.valid() || !m_paintPipeline.valid()) {
        throwResourceError("the pipelines");
    }
}

void StrokePainter::destroyDepthTexture() noexcept
{
    m_device->destroyBindGroup(m_depthGroup);
    m_device->destroyTexture(m_depthTexture);
    m_depthGroup = rhi::BindGroupHandle{};
    m_depthTexture = rhi::TextureHandle{};
    m_depthExtent = rhi::Extent2D{};
}

bool StrokePainter::ensureDepthTexture(rhi::Extent2D extent)
{
    if (m_depthTexture.valid() && m_depthExtent == extent) {
        return true;
    }
    if (m_depthTexture.valid()) {
        // 前のストロークのフレームが読んでいるかもしれない。大きさが変わるのはまれなので待つ
        if (!m_device->waitIdle()) {
            return false; // 理由はログに出ている
        }
        destroyDepthTexture();
    }
    m_depthTexture = m_device->createTexture(
        rhi::TextureDesc{.width = extent.width,
                         .height = extent.height,
                         .format = m_device->depthTextureFormat(),
                         .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::DepthTarget,
                         .mipLevels = 1,
                         .name = "Stroke view depth"});
    if (m_depthTexture.valid()) {
        const std::array entries{
            rhi::BindGroupEntry{.binding = 0, .texture = m_depthTexture, .sampler = m_depthSampler},
        };
        m_depthGroup = m_device->createBindGroup(m_depthLayout, entries, "Stroke depth bind group");
    }
    if (!m_depthTexture.valid() || !m_depthGroup.valid()) {
        log::error(kLogCategory,
                   "Cannot create the {} x {} depth texture for painting",
                   extent.width,
                   extent.height);
        destroyDepthTexture();
        return false;
    }
    m_depthExtent = extent;
    return true;
}

bool StrokePainter::recordDepth(rhi::CommandList& commands,
                                const StrokeView& view,
                                const GpuMesh& mesh)
{
    if (view.extent.width == 0 || view.extent.height == 0 || !ensureDepthTexture(view.extent)) {
        return false;
    }
    // 0（reverse-Z の一番遠い所）で塗りつぶしてから、すべての区分を描く
    if (!commands.beginRendering(rhi::TextureRenderDesc{.target = rhi::TextureHandle{},
                                                        .mipLevel = 0,
                                                        .clearColor = std::nullopt,
                                                        .depthTarget = m_depthTexture,
                                                        .clearDepth = 0.0F})) {
        return false;
    }
    const DepthConstants constants{.viewProjection = viewProjection(view)};
    commands.bindPipeline(m_depthPipeline);
    commands.pushConstants(rhi::ShaderStage::Vertex, 0, std::as_bytes(std::span(&constants, 1)));
    const std::array vertex_buffers{mesh.positions};
    commands.bindVertexBuffers(0, vertex_buffers);
    commands.bindIndexBuffer(mesh.indices, rhi::IndexType::Uint32);
    for (const MeshDraw& draw : mesh.draws) {
        commands.drawIndexed(draw.indexCount, draw.firstIndex, 0);
    }
    commands.endRendering();
    return true;
}

bool StrokePainter::addStampPage(std::vector<StampPage>& pages)
{
    StampPage page;
    page.buffer = m_device->createBuffer(rhi::BufferDesc{.size = kStampPageBytes,
                                                         .usage = rhi::BufferUsage::Uniform,
                                                         .memory = rhi::MemoryUsage::HostVisible,
                                                         .name = "Stroke stamp buffer"});
    if (!page.buffer.valid()) {
        return false;
    }
    const std::array entries{
        rhi::BindGroupEntry{.binding = 0, .buffer = page.buffer, .size = kStampPageBytes},
    };
    page.group = m_device->createBindGroup(m_stampLayout, entries, "Stroke stamp bind group");
    if (!page.group.valid()) {
        m_device->destroyBuffer(page.buffer);
        return false;
    }
    pages.push_back(page);
    return true;
}

std::vector<StrokePainter::StampBatch> StrokePainter::prepareBatches(
    std::vector<StampPage>& pages, std::span<const core::BrushStamp> stamps, rhi::Extent2D extent)
{
    const glm::vec2 size(static_cast<float>(extent.width), static_cast<float>(extent.height));
    std::vector<StampBatch> batches;
    std::vector<glm::vec4> values;
    for (std::size_t page = 0; page * kStampsPerPage < stamps.size(); ++page) {
        const std::span<const core::BrushStamp> rest = stamps.subspan(page * kStampsPerPage);
        const std::span<const core::BrushStamp> in_page = rest.first(
            std::min(rest.size(), kStampsPerPage));
        values.clear();
        for (const core::BrushStamp& stamp : in_page) {
            values.emplace_back(stamp.center, stamp.radius, 0.0F);
        }
        if ((page == pages.size() && !addStampPage(pages))
            || !m_device->writeBuffer(pages.at(page).buffer, std::as_bytes(std::span(values)), 0)) {
            break; // 理由はログに出ている。書けた分だけ塗る
        }
        for (std::size_t first = 0; first < in_page.size(); first += kStampsPerBatch) {
            const std::size_t count = std::min(in_page.size() - first, kStampsPerBatch);
            const std::optional<core::ScreenRect> rect = core::stampBounds(in_page.subspan(first,
                                                                                           count),
                                                                           size);
            if (rect) {
                batches.push_back(StampBatch{.page = page,
                                             .first = static_cast<std::uint32_t>(first),
                                             .count = static_cast<std::uint32_t>(count),
                                             .bounds = glm::vec4(toNdc(rect->min, size),
                                                                 toNdc(rect->max, size))});
            }
        }
    }
    return batches;
}

void StrokePainter::recordStamps(rhi::CommandList& commands,
                                 std::uint32_t frame_index,
                                 const StrokeView& view,
                                 const GpuMesh& mesh,
                                 std::span<const core::BrushStamp> stamps,
                                 float hardness,
                                 std::span<const StrokeTarget> targets)
{
    if (frame_index >= m_stampPages.size() || !m_depthGroup.valid()
        || m_depthExtent != view.extent) {
        return; // 深度を描けていない（理由はログに出ている）
    }
    // このフレームのバッファは、前にこの番号で送ったフレームの完了を呼び出し側が待っているので書いてよい
    std::vector<StampPage>& pages = m_stampPages.at(frame_index);
    const std::vector<StampBatch> batches = prepareBatches(pages, stamps, view.extent);
    if (batches.empty()) {
        return;
    }
    StampConstants constants{.viewProjection = viewProjection(view),
                             .cameraPosition = glm::vec4(view.camera.position, hardness),
                             .view = glm::vec4(static_cast<float>(view.extent.width),
                                               static_cast<float>(view.extent.height),
                                               kDepthTolerance,
                                               0.0F)};
    const std::array vertex_buffers{mesh.positions, mesh.normals, mesh.uvs};
    for (const StrokeTarget& target : targets) {
        // マスクの前の中身（このストロークで塗った所）に、成分の大きいほうを残して重ねる
        if (!commands.beginRendering(rhi::TextureRenderDesc{.target = target.mask,
                                                            .mipLevel = 0,
                                                            .clearColor = std::nullopt,
                                                            .depthTarget = rhi::TextureHandle{},
                                                            .clearDepth = std::nullopt})) {
            continue;
        }
        commands.bindPipeline(m_paintPipeline);
        commands.bindBindGroup(0, m_depthGroup);
        commands.bindVertexBuffers(0, vertex_buffers);
        commands.bindIndexBuffer(mesh.indices, rhi::IndexType::Uint32);
        for (const StampBatch& batch : batches) {
            constants.bounds = batch.bounds;
            constants.first = batch.first;
            constants.count = batch.count;
            commands.bindBindGroup(1, pages.at(batch.page).group);
            commands.pushConstants(kPaintStages, 0, std::as_bytes(std::span(&constants, 1)));
            for (const MeshDraw& draw : mesh.draws) {
                if (draw.materialIndex == target.materialIndex) {
                    commands.drawIndexed(draw.indexCount, draw.firstIndex, 0);
                }
            }
        }
        commands.endRendering();
    }
}

} // namespace ppa3d::render
