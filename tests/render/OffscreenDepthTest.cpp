// 深度バッファで前後関係が正しく描けるか（#30、ADR-024）。
// 重なった 2 つの三角形を、手前を先・奥を後の順に描き、重なった部分の画素の色を確かめる。
// 色は決まった画素で比べるので、基準画像は使わない。実際の GPU を使うので gpu ラベル（CI では lavapipe で実行する。ADR-031）

#include "core/Log.h"
#include "render/Image.h"
#include "render/OffscreenRenderer.h"
#include "rhi/CommandList.h"
#include "rhi/FrameRecorder.h"
#include "rhi/Handle.h"
#include "rhi/Surface.h"
#include "rhi/Types.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <ostream>
#include <vector>

namespace {

using ppa3d::core::LogSession;
using ppa3d::rhi::Color;
using ppa3d::rhi::CommandList;
using ppa3d::rhi::FrameContext;
using ppa3d::rhi::FrameRecorder;
using ppa3d::rhi::GraphicsPipelineDesc;
using ppa3d::rhi::PipelineHandle;
using ppa3d::rhi::RenderTargetFormats;
using ppa3d::rhi::ShaderHandle;
using ppa3d::rhi::vk::Device;
using ppa3d::rhi::vk::DeviceDesc;
using ppa3d::rhi::vk::Instance;
using ppa3d::test::describe;
using ppa3d::test::Image;
using ppa3d::test::LogCapture;
using ppa3d::test::LogEntry;
using ppa3d::test::OffscreenDesc;
using ppa3d::test::OffscreenRenderer;

/// overlap.vert の頂点の数（三角形 2 つ）
constexpr std::uint32_t kVertexCount = 6;

constexpr Color kClearColor{.r = 0.0F, .g = 0.0F, .b = 0.0F};

/// 画素の位置（OffscreenDesc の既定の 256×256 で）
struct Pixel
{
    std::uint32_t x = 0;
    std::uint32_t y = 0;
};
/// 中央：手前の緑と奥の赤が重なっている
constexpr Pixel kOverlap{.x = 128, .y = 128};
/// 下のほう：奥の赤だけがある（クリップ空間の y = 0.6）
constexpr Pixel kFarOnly{.x = 128, .y = 204};
/// 左上の隅：何も描かれていない
constexpr Pixel kBackground{.x = 4, .y = 4};

struct Rgb
{
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;

    friend bool operator==(const Rgb&, const Rgb&) = default;
    friend std::ostream& operator<<(std::ostream& out, const Rgb& rgb)
    {
        return out << '(' << int{rgb.red} << ", " << int{rgb.green} << ", " << int{rgb.blue} << ')';
    }
};
constexpr std::uint8_t kFull = 255;
constexpr Rgb kGreen{.green = kFull};
constexpr Rgb kRed{.red = kFull};
constexpr Rgb kBlack{};

Rgb pixelAt(const Image& image, Pixel pixel)
{
    constexpr std::size_t kChannels = 4;
    const std::size_t offset = ((static_cast<std::size_t>(pixel.y) * image.width) + pixel.x)
                               * kChannels;
    return Rgb{.red = image.rgba.at(offset),
               .green = image.rgba.at(offset + 1),
               .blue = image.rgba.at(offset + 2)};
}

/// overlap.vert / overlap.frag で、重なった 2 つの三角形を描く（rhi の抽象で書く）
class OverlapRenderer final : public FrameRecorder
{
public:
    OverlapRenderer(ppa3d::rhi::Device& device, bool depth_test)
        : m_device(&device)
        , m_depthTest(depth_test)
    {
        const std::filesystem::path dir{PPA3D_TEST_SHADER_DIR};
        m_vertexShader = device.loadShader(dir / "overlap.vert.spv");
        m_fragmentShader = device.loadShader(dir / "overlap.frag.spv");
    }

    ~OverlapRenderer() override
    {
        m_device->destroyPipeline(m_pipeline);
        m_device->destroyShader(m_fragmentShader);
        m_device->destroyShader(m_vertexShader);
    }

    OverlapRenderer(const OverlapRenderer&) = delete;
    OverlapRenderer& operator=(const OverlapRenderer&) = delete;
    OverlapRenderer(OverlapRenderer&&) = delete;
    OverlapRenderer& operator=(OverlapRenderer&&) = delete;

    [[nodiscard]] bool prepare(const RenderTargetFormats& formats) override
    {
        GraphicsPipelineDesc desc;
        desc.vertexShader = m_vertexShader;
        desc.fragmentShader = m_fragmentShader;
        desc.targets = formats;
        desc.depthTest = m_depthTest;
        desc.name = "Overlap pipeline";
        m_pipeline = m_device->createGraphicsPipeline(desc);
        return m_pipeline.valid();
    }

    void record(CommandList& commands, const FrameContext& frame) override
    {
        if (!m_pipeline.valid()) {
            return;
        }
        commands.bindPipeline(m_pipeline);
        commands.setViewport(
            ppa3d::rhi::Viewport{.width = static_cast<float>(frame.extent.width),
                                 .height = static_cast<float>(frame.extent.height)});
        commands.setScissor(ppa3d::rhi::Rect2D{.extent = frame.extent});
        commands.draw(kVertexCount, 0);
    }

private:
    ppa3d::rhi::Device* m_device;
    bool m_depthTest = false;
    ShaderHandle m_vertexShader;
    ShaderHandle m_fragmentShader;
    PipelineHandle m_pipeline;
};

/// 重なった三角形を描いて読み戻す。Validation のメッセージが出たらテストを失敗にする
Image renderOverlap(bool depth_test)
{
    LogCapture capture;
    Image image;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        EXPECT_NE(device->depthFormat(), VK_FORMAT_UNDEFINED);
        {
            OverlapRenderer overlap(*device, depth_test);
            // 描画先は renderer より先に破棄する（どちらも device より先）
            OffscreenRenderer offscreen(*device, OffscreenDesc{});
            image = offscreen.render(overlap, kClearColor);
        }
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
    return image;
}

} // namespace

TEST(OffscreenDepthTest, NearerTriangleHidesFartherOne)
{
    const Image image = renderOverlap(true);
    // 奥の赤は後から描いたが、手前の緑に隠れる
    EXPECT_EQ(pixelAt(image, kOverlap), kGreen);
    EXPECT_EQ(pixelAt(image, kFarOnly), kRed);
    EXPECT_EQ(pixelAt(image, kBackground), kBlack);
}

TEST(OffscreenDepthTest, LaterTriangleWinsWithoutDepthTest)
{
    // 深度テストが無いと、後から描いた奥の赤が上に描かれる（上のテストが深度で決まっていることの確認）
    const Image image = renderOverlap(false);
    EXPECT_EQ(pixelAt(image, kOverlap), kRed);
    EXPECT_EQ(pixelAt(image, kFarOnly), kRed);
}
