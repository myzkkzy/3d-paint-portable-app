#include "rhi/vulkan/TriangleRenderer.h"

#include "core/Log.h"
#include "rhi/vulkan/Device.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

/// triangle.vert は gl_VertexIndex（0〜2）から頂点を決める
constexpr std::uint32_t kVertexCount = 3;

} // namespace

std::unique_ptr<TriangleRenderer> TriangleRenderer::create(const Device& device,
                                                           const std::filesystem::path& shader_dir)
{
    auto renderer = std::make_unique<TriangleRenderer>(Key{});
    renderer->m_device = &device;
    renderer->m_vertexShader = ShaderModule::load(device, shader_dir / "triangle.vert.spv");
    renderer->m_fragmentShader = ShaderModule::load(device, shader_dir / "triangle.frag.spv");
    log::debug(kLogCategory, "Triangle shaders loaded from {}", shader_dir.string());
    return renderer;
}

bool TriangleRenderer::prepare(const RenderTargetFormats& formats)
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
    desc.name = "Triangle pipeline";
    m_pipeline = GraphicsPipeline::create(*m_device, desc);
    if (!m_pipeline) {
        return false; // 理由はログに出ている
    }
    m_formats = formats;
    return true;
}

void TriangleRenderer::record(const FrameContext& frame)
{
    const VkCommandBuffer command_buffer = frame.commandBuffer;
    const VkExtent2D extent = frame.extent;
    if (!m_pipeline) {
        return; // prepare に失敗した（呼び出し側が描かないので、ここには来ない）
    }
    vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->handle());

    VkViewport viewport{};
    viewport.width = static_cast<float>(extent.width);
    viewport.height = static_cast<float>(extent.height);
    viewport.maxDepth = 1.0F;
    vkCmdSetViewport(command_buffer, 0, 1, &viewport);

    VkRect2D scissor{};
    scissor.extent = extent;
    vkCmdSetScissor(command_buffer, 0, 1, &scissor);

    vkCmdDraw(command_buffer, kVertexCount, 1, 0, 0);
}

} // namespace ppa3d::rhi::vk
