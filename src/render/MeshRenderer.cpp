#include "render/MeshRenderer.h"

#include "core/Brush.h"
#include "core/Camera.h"
#include "core/Document.h"
#include "core/Lighting.h"
#include "core/Log.h"
#include "core/Mesh.h"
#include "core/PathText.h"
#include "core/StrokeTiles.h"
#include "core/Tangents.h"
#include "render/ShaderLoading.h"
#include "render/StrokePainter.h"
#include "rhi/CommandList.h"
#include "rhi/Device.h"
#include "rhi/InitError.h"

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <array>
#include <cmath>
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

/// mesh.frag の push constant（描く区分ごと。#108、ADR-074）。
///   x：高さから作る法線の深さ（高さの差 1.0 が UV の何単位の深さか。強さ × core::kHeightDepthPerStrength）
struct MaterialConstants
{
    glm::vec4 height{0.0F};
};

constexpr std::array kMaterialPushConstants{
    rhi::PushConstantRange{.stages = rhi::ShaderStage::Fragment,
                           .offset = 0,
                           .size = sizeof(MaterialConstants)},
};

/// mesh.vert・mesh.frag の UBO（std140）。mat4 と vec4 だけなので隙間はない
struct FrameUniforms
{
    glm::mat4 viewProjection{1.0F};
    /// 環境光（#107、ADR-073）。x・y：環境を回す角度の cos・sin、z：露出、w：鏡面反射の環境の最後の段
    glm::vec4 environment{1.0F, 0.0F, 1.0F, 0.0F};
    /// ブラシカーソル（#80、ADR-042。物理ピクセル）。xy：中心、z：半径、w：線の太さ（0 なら描かない）
    glm::vec4 brushCursor{0.0F};
    /// x：表示（0 ならマテリアル、1 以上なら core::Channel の値 + 1 のチャンネルだけ。#105、ADR-071）
    glm::vec4 display{0.0F};
    /// xyz：カメラの位置（ワールド座標。PBR の視線の向きに使う。#106、ADR-072）
    glm::vec4 cameraPosition{0.0F};
};
/// FrameUniforms の vec4 の数
constexpr std::size_t kFrameUniformVectors = 4;
static_assert(sizeof(FrameUniforms)
              == sizeof(glm::mat4) + (sizeof(glm::vec4) * kFrameUniformVectors));

/// カーソルを UBO の形にする（無ければ線の太さ 0 で、描かない）
glm::vec4 brushCursorUniform(const std::optional<core::BrushCursor>& cursor) noexcept
{
    if (!cursor || cursor->radius <= 0.0F || cursor->lineWidth <= 0.0F) {
        return glm::vec4(0.0F);
    }
    return {cursor->center, cursor->radius, cursor->lineWidth};
}

/// 表示を UBO の形にする（mesh.frag の kDisplayMaterial など）
glm::vec4 displayUniform(const std::optional<core::Channel>& channel) noexcept
{
    const float code = channel ? static_cast<float>(core::channelIndex(*channel) + 1) : 0.0F;
    return {code, 0.0F, 0.0F, 0.0F};
}

/// 位置（binding 0）・法線（binding 1）・UV（binding 2）・タンジェント（binding 3）は別のバッファで渡す
/// （core::Mesh と同じ持ち方。ADR-026、ADR-074）
constexpr std::array kVertexBindings{
    rhi::VertexBinding{.binding = 0, .stride = sizeof(glm::vec3)},
    rhi::VertexBinding{.binding = 1, .stride = sizeof(glm::vec3)},
    rhi::VertexBinding{.binding = 2, .stride = sizeof(glm::vec2)},
    rhi::VertexBinding{.binding = 3, .stride = sizeof(glm::vec4)},
};
constexpr std::array kVertexAttributes{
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
    rhi::VertexAttribute{.location = 3,
                         .binding = 3,
                         .format = rhi::Format::R32G32B32A32Float,
                         .offset = 0},
};
/// set 0：binding 0 にフレームの UBO（カメラは頂点シェーダー、ライティングはフラグメントシェーダーで使う）
constexpr std::array kFrameLayoutEntries{
    rhi::BindGroupLayoutEntry{.binding = 0,
                              .type = rhi::BindingType::UniformBuffer,
                              .stages = rhi::ShaderStage::Vertex | rhi::ShaderStage::Fragment},
};

[[noreturn]] void throwResourceError(std::string_view what)
{
    throw rhi::InitError(rhi::InitErrorCode::ResourceCreateFailed,
                         std::format("Failed to create {} for the mesh renderer", what));
}

/// data のバイト列を見る
template<class T>
std::span<const std::byte> asBytes(const std::vector<T>& data)
{
    return std::as_bytes(std::span(data));
}

/// GPU に送るタンジェント。mesh に無ければ、仮の (1, 0, 0, 1) で埋める。
///   UV が無いモデルは塗れず高さの合成が 1×1 なので、仮の向きでも法線は傾かない。
///   読み込んだモデル（io）と組み込みの形（core/Primitives）は、いつもタンジェントを計算してある（ADR-034、ADR-074）
std::vector<glm::vec4> tangentsOf(const core::Mesh& mesh)
{
    if (mesh.hasTangents()) {
        return mesh.tangents;
    }
    return std::vector<glm::vec4>(mesh.positions.size(), glm::vec4(1.0F, 0.0F, 0.0F, 1.0F));
}

/// data を入れる GPU のバッファを作って送る。送れなければ作ったバッファも壊して無効なハンドルを返す
rhi::BufferHandle createAndUpload(rhi::Device& device,
                                  std::span<const std::byte> data,
                                  rhi::BufferUsage usage,
                                  std::string_view name)
{
    const rhi::BufferHandle buffer = device.createBuffer(
        rhi::BufferDesc{.size = data.size(),
                        .usage = usage,
                        .memory = rhi::MemoryUsage::Device,
                        .name = name});
    if (!buffer.valid()) {
        return rhi::BufferHandle{};
    }
    if (!device.uploadBuffer(buffer, data, 0)) {
        device.destroyBuffer(buffer);
        return rhi::BufferHandle{};
    }
    return buffer;
}

/// submesh の UV が 0〜1 の外に出るか（計算の誤差ほどのはみ出しは除く）
bool usesRepeatedUvs(const core::Mesh& mesh, const core::Submesh& submesh)
{
    if (!mesh.hasUvs()) {
        return false;
    }
    constexpr float kTolerance = 1e-4F;
    const auto outside = [](float value) {
        return value < -kTolerance || value > 1.0F + kTolerance;
    };
    const auto indices = std::span(mesh.indices).subspan(submesh.firstIndex, submesh.indexCount);
    return std::ranges::any_of(indices, [&mesh, &outside](std::uint32_t index) {
        const glm::vec2& coordinates = mesh.uvs.at(index);
        return outside(coordinates.x) || outside(coordinates.y);
    });
}

/// Undo のタイルを求めるのに使う分だけを写す（位置・UV・インデックス・区分。ADR-053）
core::Mesh paintingMesh(const core::Mesh& mesh)
{
    core::Mesh result;
    result.positions = mesh.positions;
    result.uvs = mesh.uvs;
    result.indices = mesh.indices;
    result.submeshes = mesh.submeshes;
    return result;
}

} // namespace

std::unique_ptr<MeshRenderer> MeshRenderer::create(rhi::Device& device,
                                                   const std::filesystem::path& shader_dir,
                                                   const core::Model& model,
                                                   const core::EnvironmentImage* environment)
{
    auto renderer = std::make_unique<MeshRenderer>(Key{}, device);
    renderer->m_vertexShader = loadShaderOrThrow(device, shader_dir / "mesh.vert.spv");
    renderer->m_fragmentShader = loadShaderOrThrow(device, shader_dir / "mesh.frag.spv");
    log::debug(kLogCategory, "Mesh shaders loaded from {}", core::toUtf8(shader_dir));
    renderer->m_paint = PaintTextures::create(device, shader_dir);
    renderer->m_stroke = StrokePainter::create(device, shader_dir);
    renderer->m_environment
        = EnvironmentLighting::create(device,
                                      shader_dir,
                                      environment != nullptr
                                          ? *environment
                                          : core::makeUniformEnvironment(
                                                glm::vec3(core::kFallbackEnvironmentRadiance)));

    std::optional<GpuMesh> gpu = renderer->uploadModel(model);
    if (!gpu) {
        throwResourceError("the mesh data on the GPU (the model is empty, invalid or too large)");
    }
    renderer->m_model = std::move(*gpu);
    renderer->m_materials = model.materials;
    renderer->m_cpuMesh = paintingMesh(model.mesh);
    if (!renderer->m_paint->rebuild(renderer->m_materials, renderer->m_model, nullptr)) {
        throwResourceError("the composite textures");
    }
    renderer->createFrameResources();
    return renderer;
}

MeshRenderer::~MeshRenderer()
{
    // 使う側から順に壊す：pipeline → BindGroup → layout → バッファ → シェーダー
    m_device->destroyPipeline(m_pipeline);
    for (const rhi::BindGroupHandle group : m_frameGroups) {
        m_device->destroyBindGroup(group);
    }
    m_device->destroyBindGroupLayout(m_frameLayout);
    for (const rhi::BufferHandle buffer : m_frameBuffers) {
        m_device->destroyBuffer(buffer);
    }
    destroyModel(m_model);
    m_environment.reset();
    m_stroke.reset();
    m_paint.reset();
    m_device->destroyShader(m_fragmentShader);
    m_device->destroyShader(m_vertexShader);
}

std::optional<GpuMesh> MeshRenderer::uploadModel(const core::Model& model)
{
    const core::Mesh& mesh = model.mesh;
    if (!core::isValid(model) || mesh.positions.empty() || mesh.indices.empty()) {
        log::error(kLogCategory, "Cannot upload the model: it is empty or invalid");
        return std::nullopt;
    }
    GpuMesh gpu;
    gpu.positions = createAndUpload(*m_device,
                                    asBytes(mesh.positions),
                                    rhi::BufferUsage::Vertex,
                                    "Mesh position buffer");
    gpu.normals = createAndUpload(*m_device,
                                  asBytes(mesh.normals),
                                  rhi::BufferUsage::Vertex,
                                  "Mesh normal buffer");
    // UV の無いモデル（塗れない。ADR-036）は 0 で埋める。合成のテクスチャは 1×1 なので、どこを読んでも同じ色
    const std::vector<glm::vec2> no_uvs(mesh.hasUvs() ? 0 : mesh.positions.size(), glm::vec2(0.0F));
    gpu.uvs = createAndUpload(*m_device,
                              asBytes(mesh.hasUvs() ? mesh.uvs : no_uvs),
                              rhi::BufferUsage::Vertex,
                              "Mesh UV buffer");
    gpu.tangents = createAndUpload(*m_device,
                                   asBytes(tangentsOf(mesh)),
                                   rhi::BufferUsage::Vertex,
                                   "Mesh tangent buffer");
    gpu.indices = createAndUpload(*m_device,
                                  asBytes(mesh.indices),
                                  rhi::BufferUsage::Index,
                                  "Mesh index buffer");
    if (!gpu.positions.valid() || !gpu.normals.valid() || !gpu.uvs.valid() || !gpu.tangents.valid()
        || !gpu.indices.valid()) {
        log::error(kLogCategory, "Cannot upload the model to the GPU");
        destroyModel(gpu);
        return std::nullopt;
    }
    gpu.draws.reserve(mesh.submeshes.size());
    for (const core::Submesh& submesh : mesh.submeshes) {
        if (submesh.indexCount == 0) {
            continue;
        }
        gpu.draws.push_back(MeshDraw{.firstIndex = submesh.firstIndex,
                                     .indexCount = submesh.indexCount,
                                     .materialIndex = submesh.materialIndex,
                                     .repeatsTexture = usesRepeatedUvs(mesh, submesh)});
    }
    log::debug(kLogCategory,
               "Mesh uploaded: {} vertices, {} triangles, {} materials",
               mesh.vertexCount(),
               mesh.triangleCount(),
               model.materials.size());
    return gpu;
}

void MeshRenderer::destroyModel(const GpuMesh& model) noexcept
{
    // 無効なハンドルは Device が無視する
    m_device->destroyBuffer(model.indices);
    m_device->destroyBuffer(model.tangents);
    m_device->destroyBuffer(model.uvs);
    m_device->destroyBuffer(model.normals);
    m_device->destroyBuffer(model.positions);
}

bool MeshRenderer::setModel(const core::Model& model)
{
    std::optional<GpuMesh> gpu = uploadModel(model);
    if (!gpu) {
        return false;
    }
    // 前のフレームが古いバッファを読んでいるかもしれないので、GPU の処理の完了を待ってから入れ替える
    if (!m_device->waitIdle()) {
        destroyModel(*gpu);
        return false; // 理由はログに出ている
    }
    destroyModel(m_model);
    m_model = std::move(*gpu);
    m_materials = model.materials;
    m_cpuMesh = paintingMesh(model.mesh);
    m_strokeView.reset();
    m_strokeCoverage = core::ScreenCoverage{};
    // 前のドキュメントは前のモデルのものなので外す。作れなかったマテリアルは描かない（理由はログに出す）
    static_cast<void>(m_paint->rebuild(m_materials, m_model, nullptr));
    return true;
}

bool MeshRenderer::setDocument(const core::Document* document)
{
    // 前のフレームが古い合成のテクスチャを読んでいるかもしれないので、GPU の処理の完了を待ってから作り直す
    if (!m_device->waitIdle()) {
        return false; // 理由はログに出ている
    }
    return m_paint->rebuild(m_materials, m_model, document);
}

void MeshRenderer::createFrameResources()
{
    m_frameLayout = m_device->createBindGroupLayout(kFrameLayoutEntries, "Frame bind group layout");
    if (!m_frameLayout.valid()) {
        throwResourceError("the frame bind group layout");
    }
    for (std::size_t i = 0; i < rhi::kFramesInFlight; ++i) {
        const std::string buffer_name = std::format("Frame uniform buffer {}", i);
        const rhi::BufferHandle buffer = m_device->createBuffer(
            rhi::BufferDesc{.size = sizeof(FrameUniforms),
                            .usage = rhi::BufferUsage::Uniform,
                            .memory = rhi::MemoryUsage::HostVisible,
                            .name = buffer_name});
        if (!buffer.valid()) {
            throwResourceError("frame uniform buffers");
        }
        m_frameBuffers.at(i) = buffer;

        // 各フレームの BindGroup に、そのフレームの UBO を結び付ける（以後は書き換えない）
        const std::string group_name = std::format("Frame bind group {}", i);
        const std::array entries{
            rhi::BindGroupEntry{.binding = 0, .buffer = buffer, .size = sizeof(FrameUniforms)},
        };
        const rhi::BindGroupHandle group = m_device->createBindGroup(m_frameLayout,
                                                                     entries,
                                                                     group_name);
        if (!group.valid()) {
            throwResourceError("frame bind groups");
        }
        m_frameGroups.at(i) = group;
    }
}

bool MeshRenderer::prepare(const rhi::RenderTargetFormats& formats)
{
    if (m_pipeline.valid() && formats == m_formats) {
        return true;
    }
    if (m_pipeline.valid()) {
        // 形式が変わることはまれ。前の pipeline を GPU が使い終わるまで待ってから作り直す
        if (!m_device->waitIdle()) {
            return false; // 理由はログに出ている
        }
        m_device->destroyPipeline(m_pipeline);
        m_pipeline = rhi::PipelineHandle{};
        m_formats = rhi::RenderTargetFormats{};
    }

    const std::array layouts{m_frameLayout, m_paint->materialLayout(), m_environment->layout()};
    rhi::GraphicsPipelineDesc desc;
    desc.vertexShader = m_vertexShader;
    desc.fragmentShader = m_fragmentShader;
    desc.targets = formats;
    desc.depthTest = formats.depth != rhi::Format::Undefined;
    desc.vertexBindings = kVertexBindings;
    desc.vertexAttributes = kVertexAttributes;
    desc.bindGroupLayouts = layouts;
    desc.pushConstantRanges = kMaterialPushConstants;
    desc.cullMode = rhi::CullMode::Back;
    desc.name = "Mesh pipeline";
    m_pipeline = m_device->createGraphicsPipeline(desc);
    if (!m_pipeline.valid()) {
        return false; // 理由はログに出ている
    }
    m_formats = formats;
    return true;
}

void MeshRenderer::recordOffscreen(rhi::CommandList& commands, const rhi::FrameContext& frame)
{
    // 環境光の前計算は、最初のフレームで 1 回だけ（#107、ADR-073）
    m_environment->recordPrecompute(commands);
    m_paint->beginFrame();
    if (frame.stroke) {
        recordStroke(commands, frame, *frame.stroke);
    }
    // 取り消し・やり直し（ADR-053）。このフレームで書き込んだストロークの後に行う
    m_paint->recordUndoRequests(commands);
    m_paint->recordComposite(commands, m_model);
}

void MeshRenderer::commitStroke(rhi::CommandList& commands)
{
    // 書き込むテクスチャセットごとに、変わりうるタイルを求める（ADR-053）
    std::vector<std::vector<std::uint32_t>> tiles;
    const std::span<const StrokeTarget> targets = m_paint->strokeTargets();
    tiles.reserve(targets.size());
    const std::uint32_t size = m_paint->documentTextureSize();
    if (m_strokeView && m_strokeView->extent.width > 0 && m_strokeView->extent.height > 0) {
        const float aspect = static_cast<float>(m_strokeView->extent.width)
                             / static_cast<float>(m_strokeView->extent.height);
        const glm::mat4 view_projection = core::viewProjectionMatrix(m_strokeView->camera, aspect);
        for (const StrokeTarget& target : targets) {
            tiles.push_back(core::strokeTiles(m_cpuMesh,
                                              target.materialIndex,
                                              view_projection,
                                              m_strokeCoverage,
                                              size));
        }
    }
    m_paint->recordCommitStroke(commands, tiles);
    m_strokeView.reset();
    m_strokeCoverage = core::ScreenCoverage{};
}

void MeshRenderer::recordStroke(rhi::CommandList& commands,
                                const rhi::FrameContext& frame,
                                const core::StrokeFrame& stroke)
{
    const StrokeView view{.camera = frame.camera, .extent = frame.extent};
    if (stroke.begins) {
        // 前のストロークが終わっていなければ（終わりのフレームが来なかった）、ここで書き込んでおく
        if (m_paint->isStroking()) {
            commitStroke(commands);
        }
        // 頼まれた取り消し・やり直しは、新しいストロークを始める前に行う
        m_paint->recordUndoRequests(commands);
        // ストロークの間は視点が変わらないので、深度は始めに 1 回だけ描く（ADR-044）
        const std::vector<core::ChannelPaint> paints = core::channelPaints(stroke.channels,
                                                                           stroke.color);
        if (m_paint->beginStroke(paints, stroke.opacity)) {
            m_strokeView = view;
            m_strokeCoverage = core::ScreenCoverage(
                glm::uvec2(view.extent.width, view.extent.height));
            m_paint->recordClearMasks(commands);
            if (!m_stroke->recordDepth(commands, view, m_model)) {
                commitStroke(commands); // 何も塗っていないので、何も書き込まずに終わる
            }
        }
    }
    if (m_paint->isStroking()) {
        m_stroke->recordStamps(commands,
                               frame.frameIndex,
                               view,
                               m_model,
                               stroke.stamps,
                               stroke.hardness,
                               m_paint->strokeTargets());
        m_strokeCoverage.add(stroke.stamps);
        m_paint->markStrokeDirty();
        if (stroke.ends) {
            commitStroke(commands);
        }
    }
}

void MeshRenderer::record(rhi::CommandList& commands, const rhi::FrameContext& frame)
{
    if (!m_pipeline.valid() || frame.frameIndex >= rhi::kFramesInFlight || frame.extent.width == 0
        || frame.extent.height == 0) {
        return; // prepare に失敗した・描く大きさが無い（呼び出し側が描かないので、ここには来ない）
    }
    const rhi::Extent2D extent = frame.extent;

    // このフレームの UBO は、前にこの番号で送ったフレームの完了を呼び出し側が待っているので書いてよい
    const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    const float rotation = core::wrapEnvironmentRotation(frame.environmentRotation);
    const FrameUniforms uniforms{.viewProjection = core::viewProjectionMatrix(frame.camera, aspect),
                                 .environment = glm::vec4(std::cos(rotation),
                                                          std::sin(rotation),
                                                          core::kExposure,
                                                          EnvironmentLighting::specularMaxLod()),
                                 .brushCursor = brushCursorUniform(frame.brushCursor),
                                 .display = displayUniform(frame.displayChannel),
                                 .cameraPosition = glm::vec4(frame.camera.position, 1.0F)};
    if (!m_device->writeBuffer(m_frameBuffers.at(frame.frameIndex),
                               std::as_bytes(std::span(&uniforms, 1)),
                               0)) {
        return; // 理由はログに出ている
    }

    commands.bindPipeline(m_pipeline);
    commands.bindBindGroup(0, m_frameGroups.at(frame.frameIndex));
    commands.bindBindGroup(2, m_environment->group());
    commands.setViewport(rhi::Viewport{.width = static_cast<float>(extent.width),
                                       .height = static_cast<float>(extent.height)});
    commands.setScissor(rhi::Rect2D{.extent = extent});

    const std::array vertex_buffers{m_model.positions,
                                    m_model.normals,
                                    m_model.uvs,
                                    m_model.tangents};
    commands.bindVertexBuffers(0, vertex_buffers);
    commands.bindIndexBuffer(m_model.indices, rhi::IndexType::Uint32);
    for (const MeshDraw& draw : m_model.draws) {
        const rhi::BindGroupHandle material = m_paint->materialGroup(draw.materialIndex);
        if (!material.valid()) {
            continue; // 合成のテクスチャを作れなかった（理由はログに出ている）
        }
        commands.bindBindGroup(1, material);
        const MaterialConstants constants{
            .height = glm::vec4(m_paint->heightStrength(draw.materialIndex)
                                    * core::kHeightDepthPerStrength,
                                0.0F,
                                0.0F,
                                0.0F)};
        commands.pushConstants(rhi::ShaderStage::Fragment,
                               0,
                               std::as_bytes(std::span(&constants, 1)));
        commands.drawIndexed(draw.indexCount, draw.firstIndex, 0);
    }
}

} // namespace ppa3d::render
