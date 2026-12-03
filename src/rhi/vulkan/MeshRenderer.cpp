#include "rhi/vulkan/MeshRenderer.h"

#include "core/Camera.h"
#include "core/Lighting.h"
#include "core/Log.h"
#include "core/Mesh.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/InitError.h"
#include "rhi/vulkan/Uploader.h"

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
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
#include <vector>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

/// mesh.vert・mesh.frag の UBO（std140）。mat4 と vec4 だけなので隙間はない
struct FrameUniforms
{
    glm::mat4 viewProjection{1.0F};
    /// xyz：表面から光源へ向かう向き
    glm::vec4 directionToLight{0.0F};
    /// x：環境光、y：平行光源の強さ
    glm::vec4 lightIntensity{0.0F};
};
static_assert(sizeof(FrameUniforms) == sizeof(glm::mat4) + (sizeof(glm::vec4) * 2));

/// mesh.frag の push constant（区分ごとのマテリアル）
struct MaterialConstants
{
    glm::vec4 baseColor{1.0F};
};

/// 位置（binding 0）と法線（binding 1）は別のバッファで渡す（core::Mesh と同じ持ち方。ADR-026）
constexpr std::array kVertexBindings{
    VkVertexInputBindingDescription{.binding = 0,
                                    .stride = sizeof(glm::vec3),
                                    .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
    VkVertexInputBindingDescription{.binding = 1,
                                    .stride = sizeof(glm::vec3),
                                    .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
};
constexpr std::array kVertexAttributes{
    VkVertexInputAttributeDescription{.location = 0,
                                      .binding = 0,
                                      .format = VK_FORMAT_R32G32B32_SFLOAT,
                                      .offset = 0},
    VkVertexInputAttributeDescription{.location = 1,
                                      .binding = 1,
                                      .format = VK_FORMAT_R32G32B32_SFLOAT,
                                      .offset = 0},
};
constexpr std::array kPushConstantRanges{
    VkPushConstantRange{.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
                        .offset = 0,
                        .size = sizeof(MaterialConstants)},
};

[[noreturn]] void throwResourceError(std::string_view what)
{
    throw InitError(InitErrorCode::ResourceCreateFailed,
                    std::format("Failed to create {} for the mesh renderer", what));
}

/// data のバイト列を見る
template<class T>
std::span<const std::byte> asBytes(const std::vector<T>& data)
{
    return std::as_bytes(std::span(data));
}

/// data を入れる GPU のバッファを作って送る
std::optional<Buffer> createAndUpload(const Device& device,
                                      Uploader& uploader,
                                      std::span<const std::byte> data,
                                      VkBufferUsageFlags usage,
                                      std::string_view name)
{
    std::optional<Buffer> buffer = Buffer::create(device,
                                                  BufferDesc{.size = data.size(),
                                                             .usage = usage,
                                                             .memory = BufferMemory::Device,
                                                             .name = name});
    if (!buffer || !uploader.upload(*buffer, data)) {
        return std::nullopt;
    }
    return buffer;
}

} // namespace

std::unique_ptr<MeshRenderer> MeshRenderer::create(const Device& device,
                                                   Uploader& uploader,
                                                   const std::filesystem::path& shader_dir,
                                                   const core::Model& model)
{
    auto renderer = std::make_unique<MeshRenderer>(Key{});
    renderer->m_device = &device;
    renderer->m_vertexShader = ShaderModule::load(device, shader_dir / "mesh.vert.spv");
    renderer->m_fragmentShader = ShaderModule::load(device, shader_dir / "mesh.frag.spv");
    log::debug(kLogCategory, "Mesh shaders loaded from {}", shader_dir.string());

    std::optional<GpuModel> gpu = renderer->uploadModel(uploader, model);
    if (!gpu) {
        throwResourceError("the mesh data on the GPU (the model is empty, invalid or too large)");
    }
    renderer->m_model = std::move(*gpu);
    for (std::size_t i = 0; i < renderer->m_frameBuffers.size(); ++i) {
        const std::string name = std::format("Frame uniform buffer {}", i);
        const BufferDesc desc{.size = sizeof(FrameUniforms),
                              .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                              .memory = BufferMemory::HostVisible,
                              .name = name};
        std::optional<Buffer>& frame_buffer = renderer->m_frameBuffers.at(i);
        frame_buffer = Buffer::create(device, desc);
        if (!frame_buffer) {
            throwResourceError("frame uniform buffers");
        }
    }
    renderer->createDescriptors();
    return renderer;
}

std::optional<MeshRenderer::GpuModel> MeshRenderer::uploadModel(Uploader& uploader,
                                                                const core::Model& model) const
{
    const core::Mesh& mesh = model.mesh;
    if (!core::isValid(model) || mesh.positions.empty() || mesh.indices.empty()) {
        log::error(kLogCategory, "Cannot upload the model: it is empty or invalid");
        return std::nullopt;
    }
    GpuModel gpu;
    gpu.positions = createAndUpload(*m_device,
                                    uploader,
                                    asBytes(mesh.positions),
                                    VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                    "Mesh position buffer");
    gpu.normals = createAndUpload(*m_device,
                                  uploader,
                                  asBytes(mesh.normals),
                                  VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                  "Mesh normal buffer");
    gpu.indices = createAndUpload(*m_device,
                                  uploader,
                                  asBytes(mesh.indices),
                                  VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                                  "Mesh index buffer");
    if (!gpu.positions || !gpu.normals || !gpu.indices) {
        log::error(kLogCategory, "Cannot upload the model to the GPU");
        return std::nullopt;
    }
    gpu.draws.reserve(mesh.submeshes.size());
    for (const core::Submesh& submesh : mesh.submeshes) {
        if (submesh.indexCount == 0) {
            continue;
        }
        gpu.draws.push_back(
            DrawRange{.firstIndex = submesh.firstIndex,
                      .indexCount = submesh.indexCount,
                      .baseColor = model.materials.at(submesh.materialIndex).baseColor});
    }
    log::debug(kLogCategory,
               "Mesh uploaded: {} vertices, {} triangles, {} materials",
               mesh.vertexCount(),
               mesh.triangleCount(),
               model.materials.size());
    return gpu;
}

bool MeshRenderer::setModel(Uploader& uploader, const core::Model& model)
{
    std::optional<GpuModel> gpu = uploadModel(uploader, model);
    if (!gpu) {
        return false;
    }
    // 前のフレームが古いバッファを読んでいるかもしれないので、GPU の処理の完了を待ってから入れ替える
    if (vkDeviceWaitIdle(m_device->handle()) != VK_SUCCESS) {
        log::error(kLogCategory, "vkDeviceWaitIdle failed before replacing the model");
        return false;
    }
    m_model = std::move(*gpu);
    return true;
}

MeshRenderer::~MeshRenderer()
{
    // pipeline（set layout を使う）→ descriptor pool（set を解放する）→ set layout の順に破棄する
    m_pipeline.reset();
    if (m_device != nullptr) {
        const VkDevice device = m_device->handle();
        if (m_descriptorPool != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(device, m_descriptorPool, nullptr);
        }
        if (m_setLayout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device, m_setLayout, nullptr);
        }
    }
}

void MeshRenderer::createDescriptors()
{
    const VkDevice device = m_device->handle();

    // set 0：binding 0 にフレームの UBO（カメラは頂点シェーダー、ライティングはフラグメントシェーダーで使う）
    const VkDescriptorSetLayoutBinding frame_binding{
        .binding = 0,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .pImmutableSamplers = nullptr,
    };
    VkDescriptorSetLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout_info.bindingCount = 1;
    layout_info.pBindings = &frame_binding;
    if (vkCreateDescriptorSetLayout(device, &layout_info, nullptr, &m_setLayout) != VK_SUCCESS) {
        throwResourceError("the descriptor set layout");
    }
    m_device->setObjectName(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, m_setLayout, "Frame set layout");

    const VkDescriptorPoolSize pool_size{
        .type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .descriptorCount = kFramesInFlight,
    };
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = kFramesInFlight;
    pool_info.poolSizeCount = 1;
    pool_info.pPoolSizes = &pool_size;
    if (vkCreateDescriptorPool(device, &pool_info, nullptr, &m_descriptorPool) != VK_SUCCESS) {
        throwResourceError("the descriptor pool");
    }
    m_device->setObjectName(VK_OBJECT_TYPE_DESCRIPTOR_POOL,
                            m_descriptorPool,
                            "Mesh descriptor pool");

    std::array<VkDescriptorSetLayout, kFramesInFlight> layouts{};
    layouts.fill(m_setLayout);
    VkDescriptorSetAllocateInfo allocate_info{};
    allocate_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate_info.descriptorPool = m_descriptorPool;
    allocate_info.descriptorSetCount = kFramesInFlight;
    allocate_info.pSetLayouts = layouts.data();
    if (vkAllocateDescriptorSets(device, &allocate_info, m_descriptorSets.data()) != VK_SUCCESS) {
        throwResourceError("the descriptor sets");
    }

    // 各フレームの set に、そのフレームの UBO を結び付ける（以後は書き換えない）
    std::array<VkDescriptorBufferInfo, kFramesInFlight> buffer_infos{};
    std::array<VkWriteDescriptorSet, kFramesInFlight> writes{};
    for (std::size_t i = 0; i < kFramesInFlight; ++i) {
        const std::optional<Buffer>& frame_buffer = m_frameBuffers.at(i);
        if (!frame_buffer) {
            throwResourceError("frame uniform buffers"); // create で作ってあるので、ここには来ない
        }
        m_device->setObjectName(VK_OBJECT_TYPE_DESCRIPTOR_SET,
                                m_descriptorSets.at(i),
                                std::format("Frame set {}", i));
        buffer_infos.at(i) = VkDescriptorBufferInfo{
            .buffer = frame_buffer->handle(),
            .offset = 0,
            .range = sizeof(FrameUniforms),
        };
        VkWriteDescriptorSet& write = writes.at(i);
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = m_descriptorSets.at(i);
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        write.pBufferInfo = &buffer_infos.at(i);
    }
    vkUpdateDescriptorSets(device, kFramesInFlight, writes.data(), 0, nullptr);
}

bool MeshRenderer::prepare(const RenderTargetFormats& formats)
{
    if (m_pipeline && formats == m_formats) {
        return true;
    }
    if (m_pipeline) {
        // 形式が変わることはまれ。前の pipeline を GPU が使い終わるまで待ってから作り直す
        if (vkDeviceWaitIdle(m_device->handle()) != VK_SUCCESS) {
            log::error(kLogCategory, "vkDeviceWaitIdle failed before recreating the pipeline");
            return false;
        }
        m_pipeline.reset();
        m_formats = RenderTargetFormats{};
    }

    GraphicsPipelineDesc desc;
    desc.vertexShader = m_vertexShader.handle();
    desc.fragmentShader = m_fragmentShader.handle();
    desc.colorFormat = formats.color;
    desc.depthFormat = formats.depth;
    desc.depthTest = formats.depth != VK_FORMAT_UNDEFINED;
    desc.vertexBindings = kVertexBindings;
    desc.vertexAttributes = kVertexAttributes;
    desc.setLayouts = std::span(&m_setLayout, 1);
    desc.pushConstantRanges = kPushConstantRanges;
    desc.cullMode = VK_CULL_MODE_BACK_BIT;
    desc.name = "Mesh pipeline";
    m_pipeline = GraphicsPipeline::create(*m_device, desc);
    if (!m_pipeline) {
        return false; // 理由はログに出ている
    }
    m_formats = formats;
    return true;
}

void MeshRenderer::record(const FrameContext& frame)
{
    if (!m_pipeline || !m_model.positions || !m_model.normals || !m_model.indices
        || frame.frameIndex >= kFramesInFlight || frame.extent.width == 0
        || frame.extent.height == 0) {
        return; // prepare に失敗した・描く大きさが無い（呼び出し側が描かないので、ここには来ない）
    }
    const std::optional<Buffer>& frame_buffer = m_frameBuffers.at(frame.frameIndex);
    if (!frame_buffer) {
        return; // create で作ってあるので、ここには来ない
    }
    const VkCommandBuffer command_buffer = frame.commandBuffer;
    const VkExtent2D extent = frame.extent;

    // このフレームの UBO は、前にこの番号で送ったフレームの完了を呼び出し側が待っているので書いてよい
    const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    const core::ViewLighting lighting = core::viewLighting(frame.camera);
    const FrameUniforms uniforms{.viewProjection = core::viewProjectionMatrix(frame.camera, aspect),
                                 .directionToLight = glm::vec4(lighting.directionToLight, 0.0F),
                                 .lightIntensity = glm::vec4(lighting.ambient,
                                                             lighting.diffuse,
                                                             0.0F,
                                                             0.0F)};
    if (!frame_buffer->write(std::as_bytes(std::span(&uniforms, 1)))) {
        return; // 理由はログに出ている
    }

    vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->handle());
    vkCmdBindDescriptorSets(command_buffer,
                            VK_PIPELINE_BIND_POINT_GRAPHICS,
                            m_pipeline->layout(),
                            0,
                            1,
                            &m_descriptorSets.at(frame.frameIndex),
                            0,
                            nullptr);

    VkViewport viewport{};
    viewport.width = static_cast<float>(extent.width);
    viewport.height = static_cast<float>(extent.height);
    viewport.maxDepth = 1.0F;
    vkCmdSetViewport(command_buffer, 0, 1, &viewport);

    VkRect2D scissor{};
    scissor.extent = extent;
    vkCmdSetScissor(command_buffer, 0, 1, &scissor);

    const std::array vertex_buffers{m_model.positions->handle(), m_model.normals->handle()};
    const std::array<VkDeviceSize, vertex_buffers.size()> vertex_offsets{};
    vkCmdBindVertexBuffers(command_buffer,
                           0,
                           static_cast<std::uint32_t>(vertex_buffers.size()),
                           vertex_buffers.data(),
                           vertex_offsets.data());
    vkCmdBindIndexBuffer(command_buffer, m_model.indices->handle(), 0, VK_INDEX_TYPE_UINT32);
    for (const DrawRange& draw : m_model.draws) {
        const MaterialConstants material{.baseColor = draw.baseColor};
        vkCmdPushConstants(command_buffer,
                           m_pipeline->layout(),
                           VK_SHADER_STAGE_FRAGMENT_BIT,
                           0,
                           sizeof(material),
                           &material);
        vkCmdDrawIndexed(command_buffer, draw.indexCount, 1, draw.firstIndex, 0, 0);
    }
}

} // namespace ppa3d::rhi::vk
