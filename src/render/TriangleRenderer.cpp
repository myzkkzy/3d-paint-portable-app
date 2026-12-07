#include "render/TriangleRenderer.h"

#include "core/Log.h"
#include "core/PathText.h"
#include "render/ShaderLoading.h"
#include "rhi/CommandList.h"
#include "rhi/Device.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>

namespace ppa3d::render {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "render";

/// triangle.vert は gl_VertexIndex（0〜2）から頂点を決める
constexpr std::uint32_t kVertexCount = 3;

} // namespace

std::unique_ptr<TriangleRenderer> TriangleRenderer::create(rhi::Device& device,
                                                           const std::filesystem::path& shader_dir)
{
    auto renderer = std::make_unique<TriangleRenderer>(Key{}, device);
    renderer->m_vertexShader = loadShaderOrThrow(device, shader_dir / "triangle.vert.spv");
    renderer->m_fragmentShader = loadShaderOrThrow(device, shader_dir / "triangle.frag.spv");
    log::debug(kLogCategory, "Triangle shaders loaded from {}", core::toUtf8(shader_dir));
    return renderer;
}

TriangleRenderer::~TriangleRenderer()
{
    m_device->destroyPipeline(m_pipeline);
    m_device->destroyShader(m_fragmentShader);
    m_device->destroyShader(m_vertexShader);
}

bool TriangleRenderer::prepare(const rhi::RenderTargetFormats& formats)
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

    rhi::GraphicsPipelineDesc desc;
    desc.vertexShader = m_vertexShader;
    desc.fragmentShader = m_fragmentShader;
    desc.targets = formats;
    desc.name = "Triangle pipeline";
    m_pipeline = m_device->createGraphicsPipeline(desc);
    if (!m_pipeline.valid()) {
        return false; // 理由はログに出ている
    }
    m_formats = formats;
    return true;
}

void TriangleRenderer::record(rhi::CommandList& commands, const rhi::FrameContext& frame)
{
    if (!m_pipeline.valid()) {
        return; // prepare に失敗した（呼び出し側が描かないので、ここには来ない）
    }
    commands.bindPipeline(m_pipeline);
    commands.setViewport(rhi::Viewport{.width = static_cast<float>(frame.extent.width),
                                       .height = static_cast<float>(frame.extent.height)});
    commands.setScissor(rhi::Rect2D{.extent = frame.extent});
    commands.draw(kVertexCount, 0);
}

} // namespace ppa3d::render
