#include "rhi/vulkan/MeshRenderer.h"

#include "core/Camera.h"
#include "core/Log.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/InitError.h"
#include "rhi/vulkan/Uploader.h"

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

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
#include <vector>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

/// mesh.vert の UBO（std140）。mat4 は 64 バイトで隙間はない
struct CameraUniforms
{
    glm::mat4 viewProjection{1.0F};
};
static_assert(sizeof(CameraUniforms) == sizeof(glm::mat4));

static_assert(sizeof(ColoredVertex) == sizeof(glm::vec3) * 2, "mesh.vert の入力と同じ並びにする");

constexpr std::array kVertexBindings{
    VkVertexInputBindingDescription{.binding = 0,
                                    .stride = sizeof(ColoredVertex),
                                    .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
};
constexpr std::array kVertexAttributes{
    VkVertexInputAttributeDescription{.location = 0,
                                      .binding = 0,
                                      .format = VK_FORMAT_R32G32B32_SFLOAT,
                                      .offset = offsetof(ColoredVertex, position)},
    VkVertexInputAttributeDescription{.location = 1,
                                      .binding = 0,
                                      .format = VK_FORMAT_R32G32B32_SFLOAT,
                                      .offset = offsetof(ColoredVertex, color)},
};

/// 立方体の 1 面：外向きの法線 n と、面の上の 2 方向 t・b（t × b = n なので、
/// n の側から見て c−t−b → c+t−b → c+t+b → c−t+b が反時計回り）
struct CubeFace
{
    glm::vec3 normal;
    glm::vec3 tangent;
    glm::vec3 bitangent;
    glm::vec3 color; // sRGB
};

constexpr std::size_t kCubeFaceCount = 6;
constexpr float kCubeHalfSize = 0.5F;
/// 1 面の 4 頂点を 2 つの三角形（どちらも反時計回り）にする並び
constexpr std::array<std::uint16_t, 6> kFaceCorners{0, 1, 2, 0, 2, 3};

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

} // namespace

ColoredMesh coloredCube()
{
    const std::array<CubeFace, kCubeFaceCount> faces{{
        {.normal = {1, 0, 0},
         .tangent = {0, 0, -1},
         .bitangent = {0, 1, 0},
         .color = {0.937F, 0.325F, 0.314F}}, // +X 赤
        {.normal = {-1, 0, 0},
         .tangent = {0, 0, 1},
         .bitangent = {0, 1, 0},
         .color = {0.302F, 0.800F, 0.820F}}, // −X 水色
        {.normal = {0, 1, 0},
         .tangent = {1, 0, 0},
         .bitangent = {0, 0, -1},
         .color = {0.400F, 0.733F, 0.416F}}, // +Y 緑
        {.normal = {0, -1, 0},
         .tangent = {1, 0, 0},
         .bitangent = {0, 0, 1},
         .color = {0.671F, 0.278F, 0.737F}}, // −Y 紫
        {.normal = {0, 0, 1},
         .tangent = {1, 0, 0},
         .bitangent = {0, 1, 0},
         .color = {0.259F, 0.647F, 0.961F}}, // +Z 青
        {.normal = {0, 0, -1},
         .tangent = {-1, 0, 0},
         .bitangent = {0, 1, 0},
         .color = {1.000F, 0.835F, 0.310F}}, // −Z 黄
    }};

    ColoredMesh mesh;
    mesh.vertices.reserve(faces.size() * 4);
    mesh.indices.reserve(faces.size() * kFaceCorners.size());
    for (const CubeFace& face : faces) {
        const auto first = static_cast<std::uint16_t>(mesh.vertices.size());
        const glm::vec3 center = face.normal * kCubeHalfSize;
        const glm::vec3 tangent = face.tangent * kCubeHalfSize;
        const glm::vec3 bitangent = face.bitangent * kCubeHalfSize;
        for (const glm::vec3& corner : {center - tangent - bitangent,
                                        center + tangent - bitangent,
                                        center + tangent + bitangent,
                                        center - tangent + bitangent}) {
            mesh.vertices.push_back({.position = corner, .color = face.color});
        }
        for (const std::uint16_t corner : kFaceCorners) {
            mesh.indices.push_back(static_cast<std::uint16_t>(first + corner));
        }
    }
    return mesh;
}

std::unique_ptr<MeshRenderer> MeshRenderer::create(const Device& device,
                                                   Uploader& uploader,
                                                   const std::filesystem::path& shader_dir,
                                                   const ColoredMesh& mesh)
{
    auto renderer = std::make_unique<MeshRenderer>(Key{});
    renderer->m_device = &device;
    renderer->m_vertexShader = ShaderModule::load(device, shader_dir / "mesh.vert.spv");
    renderer->m_fragmentShader = ShaderModule::load(device, shader_dir / "mesh.frag.spv");
    log::debug(kLogCategory, "Mesh shaders loaded from {}", shader_dir.string());

    if (mesh.vertices.empty() || mesh.indices.empty()) {
        throwResourceError("buffers (the mesh is empty)");
    }
    renderer->m_vertexBuffer = Buffer::create(device,
                                              BufferDesc{.size = asBytes(mesh.vertices).size(),
                                                         .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                                         .memory = BufferMemory::Device,
                                                         .name = "Mesh vertex buffer"});
    renderer->m_indexBuffer = Buffer::create(device,
                                             BufferDesc{.size = asBytes(mesh.indices).size(),
                                                        .usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                                                        .memory = BufferMemory::Device,
                                                        .name = "Mesh index buffer"});
    if (!renderer->m_vertexBuffer || !renderer->m_indexBuffer) {
        throwResourceError("vertex or index buffers");
    }
    if (!uploader.upload(*renderer->m_vertexBuffer, asBytes(mesh.vertices))
        || !uploader.upload(*renderer->m_indexBuffer, asBytes(mesh.indices))) {
        throwResourceError("the mesh data on the GPU");
    }
    renderer->m_indexCount = static_cast<std::uint32_t>(mesh.indices.size());

    for (std::size_t i = 0; i < renderer->m_cameraBuffers.size(); ++i) {
        const std::string name = std::format("Camera uniform buffer {}", i);
        const BufferDesc desc{.size = sizeof(CameraUniforms),
                              .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                              .memory = BufferMemory::HostVisible,
                              .name = name};
        std::optional<Buffer>& camera_buffer = renderer->m_cameraBuffers.at(i);
        camera_buffer = Buffer::create(device, desc);
        if (!camera_buffer) {
            throwResourceError("camera uniform buffers");
        }
    }
    renderer->createDescriptors();
    log::debug(kLogCategory,
               "Mesh uploaded: {} vertices, {} indices",
               mesh.vertices.size(),
               mesh.indices.size());
    return renderer;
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

    // set 0：binding 0 にカメラの UBO（頂点シェーダーで使う）
    const VkDescriptorSetLayoutBinding camera_binding{
        .binding = 0,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
        .pImmutableSamplers = nullptr,
    };
    VkDescriptorSetLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout_info.bindingCount = 1;
    layout_info.pBindings = &camera_binding;
    if (vkCreateDescriptorSetLayout(device, &layout_info, nullptr, &m_setLayout) != VK_SUCCESS) {
        throwResourceError("the descriptor set layout");
    }
    m_device->setObjectName(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, m_setLayout, "Camera set layout");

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
        const std::optional<Buffer>& camera_buffer = m_cameraBuffers.at(i);
        if (!camera_buffer) {
            throwResourceError("camera uniform buffers"); // create で作ってあるので、ここには来ない
        }
        m_device->setObjectName(VK_OBJECT_TYPE_DESCRIPTOR_SET,
                                m_descriptorSets.at(i),
                                std::format("Camera set {}", i));
        buffer_infos.at(i) = VkDescriptorBufferInfo{
            .buffer = camera_buffer->handle(),
            .offset = 0,
            .range = sizeof(CameraUniforms),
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
    if (!m_pipeline || !m_vertexBuffer || !m_indexBuffer || frame.frameIndex >= kFramesInFlight
        || frame.extent.width == 0 || frame.extent.height == 0) {
        return; // prepare に失敗した・描く大きさが無い（呼び出し側が描かないので、ここには来ない）
    }
    const std::optional<Buffer>& camera_buffer = m_cameraBuffers.at(frame.frameIndex);
    if (!camera_buffer) {
        return; // create で作ってあるので、ここには来ない
    }
    const VkCommandBuffer command_buffer = frame.commandBuffer;
    const VkExtent2D extent = frame.extent;

    // このフレームの UBO は、前にこの番号で送ったフレームの完了を呼び出し側が待っているので書いてよい
    const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    const CameraUniforms uniforms{
        .viewProjection = core::viewProjectionMatrix(frame.camera, aspect)};
    if (!camera_buffer->write(std::as_bytes(std::span(&uniforms, 1)))) {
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

    const VkBuffer vertex_buffer = m_vertexBuffer->handle();
    const VkDeviceSize vertex_offset = 0;
    vkCmdBindVertexBuffers(command_buffer, 0, 1, &vertex_buffer, &vertex_offset);
    vkCmdBindIndexBuffer(command_buffer, m_indexBuffer->handle(), 0, VK_INDEX_TYPE_UINT16);
    vkCmdDrawIndexed(command_buffer, m_indexCount, 1, 0, 0, 0);
}

} // namespace ppa3d::rhi::vk
