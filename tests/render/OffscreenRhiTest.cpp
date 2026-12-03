// rhi の抽象（rhi::Device・rhi::CommandList）だけで立方体を描き、MeshRenderer と同じ基準画像と比べる（#36、ADR-030）。
//   MeshRenderer と同じシェーダー・頂点の並び・UBO・push constant・深度テスト・背面カリングを、
//   ハンドルとコマンドの抽象を通して指定する。基準画像（mesh-cube）と一致すれば、抽象を通しても同じ絵になる。
//   実際の GPU を使うので gpu ラベル（CI では実行しない）

#include "core/Camera.h"
#include "core/Lighting.h"
#include "core/Log.h"
#include "core/Mesh.h"
#include "core/Primitives.h"
#include "render/Image.h"
#include "render/OffscreenRenderer.h"
#include "render/ReferenceImage.h"
#include "rhi/CommandList.h"
#include "rhi/Device.h"
#include "rhi/Handle.h"
#include "rhi/Types.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/CommandList.h"
#include "rhi/vulkan/Convert.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/FrameRecorder.h"
#include "rhi/vulkan/Instance.h"

#include <gtest/gtest.h>

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace {

namespace rhi = ppa3d::rhi;

using ppa3d::core::Camera;
using ppa3d::core::LogSession;
using ppa3d::test::describe;
using ppa3d::test::Image;
using ppa3d::test::kReferenceClearColor;
using ppa3d::test::LogCapture;
using ppa3d::test::LogEntry;
using ppa3d::test::matchesReference;
using ppa3d::test::OffscreenDesc;
using ppa3d::test::OffscreenRenderer;

/// mesh.vert・mesh.frag の UBO（MeshRenderer と同じ）
struct FrameUniforms
{
    glm::mat4 viewProjection{1.0F};
    glm::vec4 directionToLight{0.0F};
    glm::vec4 lightIntensity{0.0F};
};

/// mesh.frag の push constant（MeshRenderer と同じ）
struct MaterialConstants
{
    glm::vec4 baseColor{1.0F};
};

struct DrawRange
{
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    glm::vec4 baseColor{1.0F};
};

template<class T>
std::span<const std::byte> asBytes(const std::vector<T>& data)
{
    return std::as_bytes(std::span(data));
}

/// rhi の抽象だけで立方体を描く（オフスクリーンの描画先とつなぐところだけが Vulkan の型を見る）
class RhiCubeRecorder final : public rhi::vk::FrameRecorder
{
public:
    explicit RhiCubeRecorder(rhi::vk::Device& device)
        : m_vkDevice(&device)
        , m_device(&device)
    {
        const ppa3d::core::Model model = ppa3d::core::makeCubeModel();
        const ppa3d::core::Mesh& mesh = model.mesh;
        m_positions = createAndUpload(asBytes(mesh.positions),
                                      rhi::BufferUsage::Vertex,
                                      "Cube positions");
        m_normals = createAndUpload(asBytes(mesh.normals), rhi::BufferUsage::Vertex, "Cube normals");
        m_indices = createAndUpload(asBytes(mesh.indices), rhi::BufferUsage::Index, "Cube indices");
        for (const ppa3d::core::Submesh& submesh : mesh.submeshes) {
            m_draws.push_back(
                DrawRange{.firstIndex = submesh.firstIndex,
                          .indexCount = submesh.indexCount,
                          .baseColor = model.materials.at(submesh.materialIndex).baseColor});
        }

        m_uniforms = m_device->createBuffer(rhi::BufferDesc{.size = sizeof(FrameUniforms),
                                                            .usage = rhi::BufferUsage::Uniform,
                                                            .memory = rhi::MemoryUsage::HostVisible,
                                                            .name = "Cube frame uniforms"});
        const std::array layout_entries{
            rhi::BindGroupLayoutEntry{.binding = 0,
                                      .type = rhi::BindingType::UniformBuffer,
                                      .stages = rhi::ShaderStage::Vertex
                                                | rhi::ShaderStage::Fragment},
        };
        m_layout = m_device->createBindGroupLayout(layout_entries, "Cube bind group layout");
        const std::array group_entries{rhi::BindGroupEntry{.binding = 0, .buffer = m_uniforms}};
        m_group = m_device->createBindGroup(m_layout, group_entries, "Cube bind group");

        const std::filesystem::path shader_dir(PPA3D_SHADER_DIR);
        m_vertexShader = m_device->loadShader(shader_dir / "mesh.vert.spv");
        m_fragmentShader = m_device->loadShader(shader_dir / "mesh.frag.spv");
    }

    [[nodiscard]] bool created() const noexcept
    {
        return m_positions.valid() && m_normals.valid() && m_indices.valid() && m_uniforms.valid()
               && m_layout.valid() && m_group.valid() && m_vertexShader.valid()
               && m_fragmentShader.valid();
    }

    bool prepare(const rhi::vk::RenderTargetFormats& formats) override
    {
        static constexpr std::array kBindings{
            rhi::VertexBinding{.binding = 0, .stride = sizeof(glm::vec3)},
            rhi::VertexBinding{.binding = 1, .stride = sizeof(glm::vec3)},
        };
        static constexpr std::array kAttributes{
            rhi::VertexAttribute{.location = 0, .binding = 0, .format = rhi::Format::R32G32B32Float},
            rhi::VertexAttribute{.location = 1, .binding = 1, .format = rhi::Format::R32G32B32Float},
        };
        static constexpr std::array kPushConstants{
            rhi::PushConstantRange{.stages = rhi::ShaderStage::Fragment,
                                   .offset = 0,
                                   .size = sizeof(MaterialConstants)},
        };
        const std::array layouts{m_layout};

        rhi::GraphicsPipelineDesc desc;
        desc.vertexShader = m_vertexShader;
        desc.fragmentShader = m_fragmentShader;
        desc.targets = rhi::RenderTargetFormats{.color = rhi::vk::fromVkFormat(formats.color),
                                                .depth = rhi::vk::fromVkFormat(formats.depth)};
        desc.depthTest = desc.targets.depth != rhi::Format::Undefined;
        desc.vertexBindings = kBindings;
        desc.vertexAttributes = kAttributes;
        desc.bindGroupLayouts = layouts;
        desc.pushConstantRanges = kPushConstants;
        desc.cullMode = rhi::CullMode::Back;
        desc.name = "Cube pipeline";
        m_device->destroyPipeline(m_pipeline);
        m_pipeline = m_device->createGraphicsPipeline(desc);
        return m_pipeline.valid();
    }

    void record(const rhi::vk::FrameContext& frame) override
    {
        rhi::vk::CommandList commands(*m_vkDevice, frame.commandBuffer);
        draw(commands,
             rhi::Extent2D{.width = frame.extent.width, .height = frame.extent.height},
             frame.camera);
    }

private:
    rhi::BufferHandle createAndUpload(std::span<const std::byte> data,
                                      rhi::BufferUsage usage,
                                      std::string_view name)
    {
        const rhi::BufferHandle buffer = m_device->createBuffer(
            rhi::BufferDesc{.size = data.size(), .usage = usage, .name = name});
        if (!buffer.valid() || !m_device->uploadBuffer(buffer, data, 0)) {
            return rhi::BufferHandle{};
        }
        return buffer;
    }

    /// 抽象の CommandList だけで記録する
    void draw(rhi::CommandList& commands, rhi::Extent2D extent, const Camera& camera)
    {
        const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
        const ppa3d::core::ViewLighting lighting = ppa3d::core::viewLighting(camera);
        const FrameUniforms
            uniforms{.viewProjection = ppa3d::core::viewProjectionMatrix(camera, aspect),
                     .directionToLight = glm::vec4(lighting.directionToLight, 0.0F),
                     .lightIntensity = glm::vec4(lighting.ambient, lighting.diffuse, 0.0F, 0.0F)};
        if (!m_device->writeBuffer(m_uniforms, std::as_bytes(std::span(&uniforms, 1)), 0)) {
            return;
        }

        commands.bindPipeline(m_pipeline);
        commands.bindBindGroup(0, m_group);
        commands.setViewport(rhi::Viewport{.width = static_cast<float>(extent.width),
                                           .height = static_cast<float>(extent.height)});
        commands.setScissor(rhi::Rect2D{.extent = extent});
        const std::array vertex_buffers{m_positions, m_normals};
        commands.bindVertexBuffers(0, vertex_buffers);
        commands.bindIndexBuffer(m_indices, rhi::IndexType::Uint32);
        for (const DrawRange& range : m_draws) {
            const MaterialConstants material{.baseColor = range.baseColor};
            commands.pushConstants(rhi::ShaderStage::Fragment,
                                   0,
                                   std::as_bytes(std::span(&material, 1)));
            commands.drawIndexed(range.indexCount, range.firstIndex, 0);
        }
    }

    rhi::vk::Device* m_vkDevice;
    rhi::Device* m_device;
    rhi::BufferHandle m_positions;
    rhi::BufferHandle m_normals;
    rhi::BufferHandle m_indices;
    rhi::BufferHandle m_uniforms;
    rhi::BindGroupLayoutHandle m_layout;
    rhi::BindGroupHandle m_group;
    rhi::ShaderHandle m_vertexShader;
    rhi::ShaderHandle m_fragmentShader;
    rhi::PipelineHandle m_pipeline;
    std::vector<DrawRange> m_draws;
};

/// OffscreenMeshTest.CubeMatchesReferenceImage と同じカメラと描画先
Camera obliqueCamera()
{
    const glm::vec3 position{2.0F, 1.5F, 2.5F};
    Camera camera;
    camera.position = position;
    camera.target = glm::vec3(0.0F);
    return camera;
}

constexpr OffscreenDesc kOffscreen{.width = 320, .height = 240};

} // namespace

TEST(OffscreenRhiTest, CubeDrawnThroughRhiMatchesMeshRendererReference)
{
    LogCapture capture;
    Image actual;
    std::string gpu_name;
    {
        const LogSession session(capture.config());
        const auto instance = rhi::vk::Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = rhi::vk::Device::create(*instance, rhi::vk::DeviceDesc{});
        gpu_name = device->gpu().name;
        RhiCubeRecorder cube(*device);
        ASSERT_TRUE(cube.created());
        {
            OffscreenRenderer offscreen(*device, kOffscreen);
            actual = offscreen.render(cube, kReferenceClearColor, obliqueCamera());
        }
        // リソースは Device の破棄で一緒に破棄される。その間も Validation Layer の警告・エラーがゼロであること
    }
    const std::vector<LogEntry> problems = capture.vulkanProblems();
    EXPECT_TRUE(problems.empty()) << describe(problems);
    ASSERT_EQ(actual.width, kOffscreen.width);
    ASSERT_EQ(actual.height, kOffscreen.height);
    // 基準画像は MeshRenderer で作ったもの（作り直しは OffscreenMeshTest で行う）
    EXPECT_TRUE(matchesReference("mesh-cube", actual, gpu_name));
}
