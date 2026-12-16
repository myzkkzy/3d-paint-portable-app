// Undo のタイル（#89、ADR-053）を、ラフネス（RG8）と高さ（RG16）のレイヤーで確かめる（ADR-069）。
// 形式ごとの違いだけを確かめるため、ストロークの書き込み（PaintTextures::recordCommitStroke）と
// 同じ順に UndoTiles を直接呼ぶ（ストロークを通した確かめは PaintStrokeTest。ADR-070）。GPU が必要なので gpu ラベル

#include "render/UndoTiles.h"
#include "core/Channel.h"
#include "core/Document.h"
#include "core/Log.h"
#include "core/StrokeCommand.h"
#include "core/StrokeTiles.h"
#include "render/OffscreenRenderer.h"
#include "render/ReferenceImage.h"
#include "rhi/CommandList.h"
#include "rhi/FrameRecorder.h"
#include "rhi/Handle.h"
#include "rhi/Types.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using ppa3d::core::Channel;
using ppa3d::core::LayerId;
using ppa3d::core::LogSession;
using ppa3d::render::UndoTiles;
using ppa3d::rhi::CommandList;
using ppa3d::rhi::ReadbackStatus;
using ppa3d::rhi::TextureHandle;
using ppa3d::rhi::vk::Device;
using ppa3d::rhi::vk::DeviceDesc;
using ppa3d::rhi::vk::Instance;
using ppa3d::test::describe;
using ppa3d::test::LogCapture;
using ppa3d::test::OffscreenDesc;
using ppa3d::test::OffscreenRenderer;

/// レイヤーの 1 辺（タイルは 2 × 2）
constexpr std::uint32_t kSize = 2 * ppa3d::core::kUndoTileSize;
/// 書き込むタイル（右下）
constexpr std::uint32_t kWrittenTile = 3;
constexpr LayerId kLayer{1};

/// オフスクリーンの描画の前に、渡された命令を記録する（画面には何も描かない）
class CommandRecorder final : public ppa3d::rhi::FrameRecorder
{
public:
    std::function<void(CommandList&)> offscreen;

    void recordOffscreen(CommandList& commands, const ppa3d::rhi::FrameContext& /*frame*/) override
    {
        if (offscreen) {
            offscreen(commands);
        }
    }
    [[nodiscard]] bool prepare(const ppa3d::rhi::RenderTargetFormats& /*formats*/) override
    {
        return true;
    }
    void record(CommandList& /*commands*/, const ppa3d::rhi::FrameContext& /*frame*/) override {}
};

/// texture を読み戻す（読めるまで繰り返し調べる。読めなければ空）
std::vector<std::byte> readTexture(Device& device, TextureHandle texture, std::size_t bytes)
{
    const ppa3d::rhi::ReadbackHandle readback = device.beginReadback(texture);
    if (!readback.valid()) {
        return {};
    }
    ReadbackStatus status = device.readbackStatus(readback);
    while (status == ReadbackStatus::Pending) {
        std::this_thread::yield();
        status = device.readbackStatus(readback);
    }
    std::vector<std::byte> pixels(bytes);
    const bool copied = status == ReadbackStatus::Ready && device.copyReadback(readback, pixels);
    device.destroyReadback(readback);
    return copied ? pixels : std::vector<std::byte>{};
}

/// i 番目のバイトが i × step + offset の画素
struct BytePattern
{
    std::size_t step = 1;
    std::size_t offset = 0;
};

/// 書き込む前と後の画素は、バイトごとに違う値にする
constexpr BytePattern kBefore{.step = 7, .offset = 0};
constexpr BytePattern kPainted{.step = 13, .offset = 5};

std::vector<std::byte> makePixels(std::size_t bytes, BytePattern pattern)
{
    std::vector<std::byte> pixels(bytes);
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        pixels.at(i) = static_cast<std::byte>((i * pattern.step) + pattern.offset);
    }
    return pixels;
}

/// base の、書き込むタイル（kWrittenTile）だけを painted にした画素
std::vector<std::byte> withWrittenTile(std::vector<std::byte> base,
                                       const std::vector<std::byte>& painted,
                                       std::size_t texel_bytes)
{
    const ppa3d::core::TileRect rect = ppa3d::core::tileRect(kWrittenTile, kSize);
    for (std::uint32_t row = rect.y; row < rect.y + rect.height; ++row) {
        const std::size_t begin = ((std::size_t{row} * kSize) + rect.x) * texel_bytes;
        const std::size_t end = begin + (std::size_t{rect.width} * texel_bytes);
        for (std::size_t i = begin; i < end; ++i) {
            base.at(i) = painted.at(i);
        }
    }
    return base;
}

/// 書き込むタイルの四角（PaintTextures の tileRects と同じ）
std::array<ppa3d::rhi::Rect2D, 1> writtenRects()
{
    const ppa3d::core::TileRect tile = ppa3d::core::tileRect(kWrittenTile, kSize);
    return {ppa3d::rhi::Rect2D{.x = static_cast<std::int32_t>(tile.x),
                               .y = static_cast<std::int32_t>(tile.y),
                               .extent = ppa3d::rhi::Extent2D{.width = tile.width,
                                                              .height = tile.height}}};
}

/// チャンネル（RG8 のラフネスか RG16 の高さ）のレイヤーと、塗った後の画素のテクスチャを持つ
class UndoTilesTest : public testing::TestWithParam<Channel>
{
protected:
    void SetUp() override
    {
        m_session = std::make_unique<LogSession>(m_capture.config());
        m_instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        m_device = Device::create(*m_instance, DeviceDesc{});
        m_offscreen = std::make_unique<OffscreenRenderer>(*m_device, OffscreenDesc{});
        m_tiles = std::make_shared<UndoTiles>(*m_device);
        m_tiles->setSelf(m_tiles);
        m_layer = createLayerTexture("Undo test layer");
        m_painted = createLayerTexture("Undo test painted");
    }

    void TearDown() override
    {
        // 描画は毎回 GPU の完了を待つので、ここで壊してよい
        m_tiles.reset();
        m_offscreen.reset();
        m_device->destroyTexture(m_layer);
        m_device->destroyTexture(m_painted);
        m_device.reset();
        m_instance.reset();
        const std::vector<ppa3d::test::LogEntry> problems = m_capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }

    [[nodiscard]] static std::size_t texelBytes()
    {
        return ppa3d::core::bytesPerTexel(ppa3d::core::channelFormat(GetParam()));
    }
    [[nodiscard]] static std::size_t textureBytes()
    {
        return std::size_t{kSize} * kSize * texelBytes();
    }

    /// commands を記録した 1 フレームを描き、GPU の完了を待つ
    void renderFrame(std::function<void(CommandList&)> commands)
    {
        m_recorder.offscreen = std::move(commands);
        static_cast<void>(m_offscreen->render(m_recorder, ppa3d::test::kReferenceClearColor));
    }

    /// ストローク 1 回分を書き込む（PaintTextures::recordCommitStroke と同じ順）
    void writeStroke()
    {
        renderFrame([this](CommandList& commands) {
            m_tiles->beginFrame();
            const std::array<std::uint32_t, 1> written{kWrittenTile};
            const std::array<ppa3d::rhi::Rect2D, 1> rects = writtenRects();
            const std::optional<std::size_t> slot
                = m_tiles->recordBefore(commands, 0, kLayer, GetParam(), m_layer, kSize, written);
            commands.copyTexture(ppa3d::rhi::TextureCopy{.source = m_painted,
                                                         .destination = m_layer,
                                                         .regions = rects});
            if (slot) {
                m_tiles->recordAfter(commands, *slot, m_painted);
            }
            m_tiles->finishStroke();
        });
    }

    /// 頼まれた取り消し・やり直しを、次のフレームでバッファからレイヤーに写す
    void applyRequests()
    {
        renderFrame([this](CommandList& commands) {
            m_tiles->beginFrame();
            m_tiles->recordRequests(
                commands,
                [this](LayerId layer_id, Channel channel) {
                    return layer_id == kLayer && channel == GetParam() ? m_layer : TextureHandle{};
                },
                [](std::size_t /*texture_set*/, LayerId /*layer_id*/) {});
        });
    }

    [[nodiscard]] std::vector<std::byte> readLayer() const
    {
        return readTexture(*m_device, m_layer, textureBytes());
    }

    /// レイヤーに before、塗った後のテクスチャに painted を送る
    [[nodiscard]] bool upload(const std::vector<std::byte>& before,
                              const std::vector<std::byte>& painted)
    {
        return m_layer.valid() && m_painted.valid() && m_device->uploadTexture(m_layer, before)
               && m_device->uploadTexture(m_painted, painted);
    }

    [[nodiscard]] std::vector<std::unique_ptr<ppa3d::core::PixelChange>> takeChanges()
    {
        return m_tiles->takeChanges();
    }

private:
    /// レイヤーのテクスチャと同じ形式・用途（PaintTextures::createLayerTexture）
    [[nodiscard]] TextureHandle createLayerTexture(const char* name)
    {
        const ppa3d::rhi::Format format = GetParam() == Channel::Height
                                              ? ppa3d::rhi::Format::R16G16Unorm
                                              : ppa3d::rhi::Format::R8G8Unorm;
        return m_device->createTexture(
            ppa3d::rhi::TextureDesc{.width = kSize,
                                    .height = kSize,
                                    .format = format,
                                    .usage = ppa3d::rhi::TextureUsage::Sampled
                                             | ppa3d::rhi::TextureUsage::ColorTarget
                                             | ppa3d::rhi::TextureUsage::TransferSource,
                                    .mipLevels = 1,
                                    .name = name});
    }

    LogCapture m_capture;
    std::unique_ptr<LogSession> m_session;
    std::unique_ptr<Instance> m_instance;
    std::unique_ptr<Device> m_device;
    std::unique_ptr<OffscreenRenderer> m_offscreen;
    std::shared_ptr<UndoTiles> m_tiles;
    CommandRecorder m_recorder;
    TextureHandle m_layer;
    TextureHandle m_painted;
};

} // namespace

TEST_P(UndoTilesTest, UndoAndRedoRestoreTheTileExactly)
{
    const std::vector<std::byte> before = makePixels(textureBytes(), kBefore);
    const std::vector<std::byte> painted = makePixels(textureBytes(), kPainted);
    ASSERT_TRUE(upload(before, painted));
    const std::vector<std::byte> after = withWrittenTile(before, painted, texelBytes());

    writeStroke();
    EXPECT_EQ(readLayer(), after); // 書き込んだタイルだけが変わる
    std::vector<std::unique_ptr<ppa3d::core::PixelChange>> changes = takeChanges();
    ASSERT_EQ(changes.size(), 1U);

    changes.front()->undo();
    applyRequests();
    EXPECT_EQ(readLayer(), before);
    changes.front()->redo();
    applyRequests();
    EXPECT_EQ(readLayer(), after);
}

INSTANTIATE_TEST_SUITE_P(ValueChannels,
                         UndoTilesTest,
                         testing::Values(Channel::Roughness, Channel::Height),
                         [](const testing::TestParamInfo<Channel>& info) {
                             return std::string(ppa3d::core::channelName(info.param));
                         });
