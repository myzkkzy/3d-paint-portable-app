// 表示用の合成（#81、ADR-043）。ドキュメントのベースの値から始めてレイヤーを重ねた合成のテクスチャを、
//   メッシュが UV で読んで描くことを、オフスクリーンに描いた画素で確かめる。
//   実際の GPU を使うので gpu ラベル（CI では lavapipe で実行する。ADR-031）。
//
//   正方形（xy 平面、+Z 向き、UV は全体で 0〜1）を +Z の側から見る。
//   ライティングの式に依存しないよう、ベースカラーだけの陰の無い表示（#105、ADR-071）で描く。
//   同じカメラで白いマテリアル（ドキュメントなし）を描いた画素を「白の明るさ」とし、
//   合成の色 × 白の明るさ になるかを見る（PBR の鏡面反射（#106）は色に関係なく白を足すので、陰を付けた表示では成り立たない）

#include "core/Brush.h"
#include "core/Camera.h"
#include "core/Channel.h"
#include "core/Command.h"
#include "core/Document.h"
#include "core/LayerCommands.h"
#include "core/Log.h"
#include "core/Mesh.h"
#include "core/NewDocument.h"
#include "core/SpanAt.h"
#include "render/Image.h"
#include "render/LayerThumbnails.h"
#include "render/MeshRenderer.h"
#include "render/OffscreenRenderer.h"
#include "render/PaintTextures.h"
#include "render/ReferenceImage.h"
#include "rhi/Handle.h"
#include "rhi/Types.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"

#include <gtest/gtest.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using ppa3d::core::Camera;
using ppa3d::core::Channel;
using ppa3d::core::Document;
using ppa3d::core::LogSession;
using ppa3d::core::Model;
using ppa3d::render::MeshRenderer;
using ppa3d::rhi::vk::Device;
using ppa3d::rhi::vk::DeviceDesc;
using ppa3d::rhi::vk::Instance;
using ppa3d::test::describe;
using ppa3d::test::Image;
using ppa3d::test::LogCapture;
using ppa3d::test::LogEntry;
using ppa3d::test::OffscreenDesc;
using ppa3d::test::OffscreenRenderer;

constexpr OffscreenDesc kOffscreen{.width = 160, .height = 120};
/// 背景（黒。正方形の外に出たらすぐ分かる）
constexpr ppa3d::rhi::Color kBackground{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
/// 色の比較の余裕（リニア）。sRGB の 8bit への丸め（合成と描画先の 2 回）と GPU ごとの差を見込む
constexpr float kTolerance = 0.02F;
constexpr std::uint32_t kBytesPerTexel = 4;
constexpr std::uint8_t kFull = 255;

/// 正方形の三角形 2 つのインデックスの数
constexpr std::uint32_t kQuadIndexCount = 6;

/// 原点を中心にした一辺 2 の正方形（+Z 向き）。UV は左上が (0, 0)、マテリアルは白 1 つ
Model makeQuad()
{
    Model model;
    model.mesh.positions = {{-1.0F, -1.0F, 0.0F},
                            {1.0F, -1.0F, 0.0F},
                            {1.0F, 1.0F, 0.0F},
                            {-1.0F, 1.0F, 0.0F}};
    model.mesh.normals.assign(model.mesh.positions.size(), glm::vec3(0.0F, 0.0F, 1.0F));
    model.mesh.uvs = {{0.0F, 1.0F}, {1.0F, 1.0F}, {1.0F, 0.0F}, {0.0F, 0.0F}};
    model.mesh.indices = {0, 1, 2, 0, 2, 3};
    model.mesh.submeshes = {
        ppa3d::core::Submesh{.firstIndex = 0, .indexCount = kQuadIndexCount, .materialIndex = 0}};
    model.materials = {ppa3d::core::Material{.name = "White", .baseColor = glm::vec4(1.0F)}};
    return model;
}

/// 正方形のテクスチャセット 1 つのドキュメント（256 × 256）
Document makeDocument(const glm::vec4& base_color)
{
    const ppa3d::core::NewDocumentPlan
        plan{.resolution = ppa3d::core::TextureResolution::Size256,
             .textureSets = {ppa3d::core::TextureSetPlan{.materialIndex = 0,
                                                         .name = "White",
                                                         .initialBaseColor = base_color}}};
    return Document::create(plan, "Layer 1");
}

/// makeDocument のテクスチャの 1 辺
constexpr std::uint32_t kDocumentSize = 256;

/// 描画先（sRGB の 8bit）の値をリニアに戻す
float linearFromSrgb8(std::uint8_t value)
{
    constexpr float kMax = 255.0F;
    constexpr float kLinearThreshold = 0.04045F;
    constexpr float kLinearScale = 12.92F;
    constexpr float kOffset = 0.055F;
    constexpr float kGamma = 2.4F;
    const float srgb = static_cast<float>(value) / kMax;
    return srgb <= kLinearThreshold ? srgb / kLinearScale
                                    : std::pow((srgb + kOffset) / (1.0F + kOffset), kGamma);
}

/// 画素の位置
struct Pixel
{
    std::uint32_t column = 0;
    std::uint32_t row = 0;
};

/// pixel の色（リニア）
glm::vec3 linearAt(const Image& image, Pixel pixel)
{
    const std::size_t offset = ((static_cast<std::size_t>(pixel.row) * image.width) + pixel.column)
                               * kBytesPerTexel;
    return {linearFromSrgb8(image.rgba.at(offset)),
            linearFromSrgb8(image.rgba.at(offset + 1)),
            linearFromSrgb8(image.rgba.at(offset + 2))};
}

glm::vec3 centerOf(const Image& image)
{
    return linearAt(image, Pixel{.column = image.width / 2, .row = image.height / 2});
}

/// actual が expected と各成分 kTolerance 以内か
testing::AssertionResult isNear(const glm::vec3& actual, const glm::vec3& expected)
{
    for (int i = 0; i < 3; ++i) {
        if (std::abs(actual[i] - expected[i]) > kTolerance) {
            return testing::AssertionFailure() << "actual (" << actual.r << ", " << actual.g << ", "
                                               << actual.b << ") expected (" << expected.r << ", "
                                               << expected.g << ", " << expected.b << ")";
        }
    }
    return testing::AssertionSuccess();
}

/// 画像の中央の (2 × radius + 1) 四方の画素が、どれも expected と各成分 kTolerance 以内か
testing::AssertionResult centerIsNear(const Image& image,
                                      std::uint32_t radius,
                                      const glm::vec3& expected)
{
    const Pixel center{.column = image.width / 2, .row = image.height / 2};
    for (std::uint32_t row = center.row - radius; row <= center.row + radius; ++row) {
        for (std::uint32_t column = center.column - radius; column <= center.column + radius;
             ++column) {
            testing::AssertionResult result = isNear(linearAt(image,
                                                              Pixel{.column = column, .row = row}),
                                                     expected);
            if (!result) {
                return result << " at (" << column << ", " << row << ")";
            }
        }
    }
    return testing::AssertionSuccess();
}

/// RGBA8（sRGB）のテクセルの色。不透明度はいつも最大
struct Texel
{
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;
};

constexpr Texel kRed{.red = kFull, .green = 0, .blue = 0};
constexpr Texel kBlue{.red = 0, .green = 0, .blue = kFull};

void setTexel(std::span<std::byte> texels, std::size_t index, Texel texel)
{
    const std::size_t offset = index * kBytesPerTexel;
    ppa3d::core::spanAt(texels, offset) = std::byte{texel.red};
    ppa3d::core::spanAt(texels, offset + 1) = std::byte{texel.green};
    ppa3d::core::spanAt(texels, offset + 2) = std::byte{texel.blue};
    ppa3d::core::spanAt(texels, offset + 3) = std::byte{kFull};
}

/// 1 色のテクスチャ（kDocumentSize 四方）の中身
std::vector<std::byte> solidTexels(Texel texel)
{
    constexpr std::size_t kCount = static_cast<std::size_t>(kDocumentSize) * kDocumentSize;
    std::vector<std::byte> texels(kCount * kBytesPerTexel);
    for (std::size_t i = 0; i < kCount; ++i) {
        setTexel(texels, i, texel);
    }
    return texels;
}

/// 1 テクセルごとに赤と青が入れ替わる市松模様（kDocumentSize 四方）
std::vector<std::byte> checkerTexels()
{
    std::vector<std::byte> texels = solidTexels(kRed);
    for (std::uint32_t row = 0; row < kDocumentSize; ++row) {
        for (std::uint32_t column = row % 2; column < kDocumentSize; column += 2) {
            setTexel(texels, (static_cast<std::size_t>(row) * kDocumentSize) + column, kBlue);
        }
    }
    return texels;
}

/// GPU と、正方形を描く MeshRenderer（最初はドキュメントなし）。Validation のメッセージを集める
class PaintScene
{
public:
    PaintScene()
        : m_session(std::make_unique<LogSession>(m_capture.config()))
        , m_instance(Instance::create(ppa3d::test::testInstanceDesc(true)))
        , m_device(Device::create(*m_instance, DeviceDesc{}))
        , m_mesh(MeshRenderer::create(*m_device, PPA3D_SHADER_DIR, makeQuad()))
        , m_offscreen(std::make_unique<OffscreenRenderer>(*m_device, kOffscreen))
    {}

    [[nodiscard]] MeshRenderer& mesh() { return *m_mesh; }

    [[nodiscard]] Image render(const Camera& camera = Camera{})
    {
        return m_offscreen
            ->render(*m_mesh, kBackground, camera, std::nullopt, std::nullopt, Channel::BaseColor);
    }

    /// 1 チャンネルだけの表示で描く（#105）
    [[nodiscard]] Image renderChannel(Channel channel)
    {
        return m_offscreen
            ->render(*m_mesh, kBackground, Camera{}, std::nullopt, std::nullopt, channel);
    }

    /// 1 フレーム描いて合成し、テクスチャセット 0 の channel の合成のテクスチャを読む（#105）。
    /// rgba にはテクスチャの形式のままのバイト列が入る
    [[nodiscard]] std::optional<Image> readChannelComposite(Channel channel)
    {
        static_cast<void>(render());
        auto& paint = m_mesh->paintTextures();
        ppa3d::render::LayerRead read = paint.pollChannelComposite(0, channel);
        while (read.status == ppa3d::rhi::ReadbackStatus::Pending) {
            std::this_thread::yield();
            read = paint.pollChannelComposite(0, channel);
        }
        if (read.status != ppa3d::rhi::ReadbackStatus::Ready) {
            return std::nullopt;
        }
        return Image{.width = read.image.width,
                     .height = read.image.height,
                     .rgba = std::move(read.image.pixels)};
    }

    [[nodiscard]] std::string gpuName() const { return m_device->gpu().name; }

    /// 1 フレーム描いて合成し、書き出しと同じく合成のテクスチャ（テクスチャセット 0）を読み戻す
    [[nodiscard]] std::optional<Image> readComposite()
    {
        static_cast<void>(render());
        auto& paint = m_mesh->paintTextures();
        ppa3d::render::CompositeRead read = paint.pollComposite(0);
        while (read.status == ppa3d::rhi::ReadbackStatus::Pending) {
            std::this_thread::yield();
            read = paint.pollComposite(0);
        }
        if (read.status != ppa3d::rhi::ReadbackStatus::Ready) {
            return std::nullopt;
        }
        return Image{.width = read.image.width,
                     .height = read.image.height,
                     .rgba = std::move(read.image.pixels)};
    }

    /// プロジェクトの保存と同じく、layer の channel のテクスチャを読む（1 フレーム描いてから）。
    /// rgba にはテクスチャの形式のままのバイト列が入る
    [[nodiscard]] std::optional<Image> readLayer(ppa3d::core::LayerId layer,
                                                 Channel channel = Channel::BaseColor)
    {
        static_cast<void>(render());
        auto& paint = m_mesh->paintTextures();
        ppa3d::render::LayerRead read = paint.pollLayer(layer, channel);
        while (read.status == ppa3d::rhi::ReadbackStatus::Pending) {
            std::this_thread::yield();
            read = paint.pollLayer(layer, channel);
        }
        if (read.status != ppa3d::rhi::ReadbackStatus::Ready) {
            return std::nullopt;
        }
        return Image{.width = read.image.width,
                     .height = read.image.height,
                     .rgba = std::move(read.image.pixels)};
    }

    /// テクスチャセット 0 の layer_index 番目のレイヤーの channel を確保し、texels を入れる
    [[nodiscard]] testing::AssertionResult fillLayer(Document& document,
                                                     std::size_t layer_index,
                                                     std::span<const std::byte> texels,
                                                     Channel channel = Channel::BaseColor)
    {
        ppa3d::core::Layer& layer = document.textureSets().front().layers.at(layer_index);
        layer.allocate(channel);
        const ppa3d::rhi::TextureHandle texture = m_mesh->paintTextures()
                                                      .ensureLayerTexture(layer.id(), channel);
        if (!texture.valid() || !m_device->uploadTexture(texture, texels)) {
            return testing::AssertionFailure() << "cannot fill the layer texture";
        }
        m_mesh->paintTextures().markDirty(0);
        return testing::AssertionSuccess();
    }

    /// 描画先 → renderer → device → instance の順に壊し、Validation Layer などの問題があれば失敗にする
    [[nodiscard]] testing::AssertionResult finish()
    {
        m_offscreen.reset();
        m_mesh.reset();
        m_device.reset();
        m_instance.reset();
        const std::vector<LogEntry> problems = m_capture.vulkanProblems();
        if (!problems.empty()) {
            return testing::AssertionFailure() << describe(problems);
        }
        return testing::AssertionSuccess();
    }

private:
    LogCapture m_capture;
    std::unique_ptr<LogSession> m_session;
    std::unique_ptr<Instance> m_instance;
    std::unique_ptr<Device> m_device;
    std::unique_ptr<MeshRenderer> m_mesh;
    std::unique_ptr<OffscreenRenderer> m_offscreen;
};

} // namespace

TEST(PaintCompositeTest, StartsFromTheBaseColor)
{
    // ドキュメントが無ければマテリアルの基本色（白）、あればベースの値で描く。
    // sRGB の変換が 1 回だけなら、色 × 白の明るさ になる（2 回変換すると暗くなる）
    PaintScene scene;
    const glm::vec3 white = centerOf(scene.render());
    ASSERT_GT(white.r, 0.1F) << "the quad is not drawn";

    const glm::vec4 base_color{0.5F, 0.25F, 1.0F, 1.0F};
    Document document = makeDocument(base_color);
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    EXPECT_TRUE(isNear(centerOf(scene.render()), glm::vec3(base_color) * white.r));

    // ドキュメントを外すと、マテリアルの基本色に戻る
    ASSERT_TRUE(scene.mesh().setDocument(nullptr));
    EXPECT_TRUE(isNear(centerOf(scene.render()), white));
    EXPECT_TRUE(scene.finish());
}

TEST(PaintCompositeTest, LayersAreBlendedWithOpacity)
{
    PaintScene scene;
    const glm::vec3 white = centerOf(scene.render());
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    ASSERT_TRUE(scene.fillLayer(document, 0, solidTexels(kRed)));
    ppa3d::core::Layer& bottom = document.textureSets().front().layers.front();

    // 不透明度 0.5 の赤を白に重ねる（リニアで混ぜる）
    constexpr float kHalf = 0.5F;
    bottom.setOpacity(kHalf);
    scene.mesh().paintTextures().markDirty(0);
    EXPECT_TRUE(isNear(centerOf(scene.render()), glm::vec3(1.0F, kHalf, kHalf) * white.r));

    // 隠したレイヤーは合成に含めない
    bottom.setVisible(false);
    scene.mesh().paintTextures().markDirty(0);
    EXPECT_TRUE(isNear(centerOf(scene.render()), white));

    // 上のレイヤー（不透明な青）は下のレイヤーを覆う
    bottom.setVisible(true);
    document.addLayer(0, "Layer 2", 1);
    ASSERT_TRUE(scene.fillLayer(document, 1, solidTexels(kBlue)));
    EXPECT_TRUE(isNear(centerOf(scene.render()), glm::vec3(0.0F, 0.0F, 1.0F) * white.r));
    EXPECT_TRUE(scene.finish());
}

TEST(PaintCompositeTest, MipmapsAverageSmallDetails)
{
    // 1 テクセルごとの赤と青の市松模様を、遠くから小さく見る。ミップマップを作っていれば、
    // どの画素も赤と青の平均（紫）になる。作っていなければ、画素ごとに赤や青に偏る
    PaintScene scene;
    Camera far;
    constexpr float kFarDistance = 30.0F;
    far.position = glm::vec3(0.0F, 0.0F, kFarDistance);
    const glm::vec3 white = centerOf(scene.render(far));
    ASSERT_GT(white.r, 0.1F) << "the quad is not drawn";

    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    ASSERT_TRUE(scene.fillLayer(document, 0, checkerTexels()));

    // 正方形は画面の中央の 10 画素四方ほど。中央の 5 × 5 画素を見る
    constexpr float kHalf = 0.5F;
    constexpr std::uint32_t kRadius = 2;
    EXPECT_TRUE(centerIsNear(scene.render(far), kRadius, glm::vec3(kHalf, 0.0F, kHalf) * white.r));
    EXPECT_TRUE(scene.finish());
}

TEST(PaintCompositeTest, DeletedLayerIsKeptForUndoAndReleasedWhenDropped)
{
    // レイヤーを消すと合成から外れ、取り消すと同じ画素で戻る。消したまま履歴から捨てると、
    // GPU が使い終わってからテクスチャを壊す（#90、ADR-054）
    PaintScene scene;
    const glm::vec3 white = centerOf(scene.render());
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    ASSERT_TRUE(scene.fillLayer(document, 0, solidTexels(kRed)));
    const ppa3d::core::LayerId top = document.addLayer(0, "Layer 2", 1);
    ASSERT_TRUE(scene.fillLayer(document, 1, solidTexels(kBlue)));
    const glm::vec3 red = glm::vec3(1.0F, 0.0F, 0.0F) * white.r;
    const glm::vec3 blue = glm::vec3(0.0F, 0.0F, 1.0F) * white.r;
    ASSERT_TRUE(isNear(centerOf(scene.render()), blue));

    auto& paint = scene.mesh().paintTextures();
    {
        ppa3d::core::CommandHistory history;
        ASSERT_TRUE(
            history.execute(std::make_unique<ppa3d::core::DeleteLayerCommand>(top,
                                                                              paint.layerReleaser()),
                            document));
        paint.markAllDirty();
        EXPECT_TRUE(isNear(centerOf(scene.render()), red));

        ASSERT_TRUE(history.undo(document));
        paint.markAllDirty();
        EXPECT_TRUE(isNear(centerOf(scene.render()), blue));

        ASSERT_TRUE(history.redo(document));
        paint.markAllDirty();
        EXPECT_TRUE(isNear(centerOf(scene.render()), red));
        EXPECT_TRUE(paint.layerTexture(top, Channel::BaseColor).valid());
    } // 消したまま履歴を捨てる

    // 前のフレームが読み終わるまでは残し、その後に壊す
    static_cast<void>(scene.render());
    EXPECT_TRUE(paint.layerTexture(top, Channel::BaseColor).valid());
    for (std::uint32_t i = 0; i < ppa3d::rhi::kFramesInFlight; ++i) {
        static_cast<void>(scene.render());
    }
    EXPECT_FALSE(paint.layerTexture(top, Channel::BaseColor).valid());
    EXPECT_TRUE(isNear(centerOf(scene.render()), red));
    EXPECT_TRUE(scene.finish());
}

TEST(PaintCompositeTest, ReleaserFromAnEarlierDocumentDoesNothing)
{
    // ドキュメントを作り直すと ID が 1 から始まるので、前のドキュメントの頼みで新しいレイヤーを壊さない
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    const ppa3d::core::LayerReleaser old_releaser = scene.mesh().paintTextures().layerReleaser();

    Document next = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&next));
    ASSERT_TRUE(scene.fillLayer(next, 0, solidTexels(kRed)));
    const ppa3d::core::LayerId layer = next.textureSets().front().layers.front().id();
    old_releaser(layer);
    for (std::uint32_t i = 0; i <= ppa3d::rhi::kFramesInFlight; ++i) {
        static_cast<void>(scene.render());
    }
    EXPECT_TRUE(scene.mesh().paintTextures().layerTexture(layer, Channel::BaseColor).valid());
    EXPECT_TRUE(scene.finish());
}

namespace {

/// thumbnail の (column, row) の RGBA
std::array<std::uint8_t, 4> thumbnailTexel(const ppa3d::render::LayerThumbnail& thumbnail,
                                           std::uint32_t column,
                                           std::uint32_t row)
{
    const std::size_t offset = ((static_cast<std::size_t>(row) * thumbnail.image.width) + column)
                               * kBytesPerTexel;
    return {thumbnail.image.pixels.at(offset),
            thumbnail.image.pixels.at(offset + 1),
            thumbnail.image.pixels.at(offset + 2),
            thumbnail.image.pixels.at(offset + 3)};
}

} // namespace

TEST(PaintCompositeTest, ThumbnailIsTheShrunkLayer)
{
    // 左半分が赤、右半分が透明で、右半分に 1 テクセル幅の縦線があるレイヤーを、64 × 64 に縮めて読み戻す（#91、ADR-055）
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    std::vector<std::byte> texels = solidTexels(kRed);
    constexpr std::uint32_t kLineColumn = 193; // サムネイルの 48 列目（192〜195 テクセル）の中
    for (std::uint32_t row = 0; row < kDocumentSize; ++row) {
        for (std::uint32_t column = kDocumentSize / 2; column < kDocumentSize; ++column) {
            if (column != kLineColumn) {
                const std::size_t offset = ((static_cast<std::size_t>(row) * kDocumentSize) + column)
                                           * kBytesPerTexel;
                std::fill_n(texels.begin() + static_cast<std::ptrdiff_t>(offset),
                            kBytesPerTexel,
                            std::byte{0});
            }
        }
    }
    ASSERT_TRUE(scene.fillLayer(document, 0, texels));
    auto& paint = scene.mesh().paintTextures();
    const ppa3d::core::LayerId layer = document.textureSets().front().layers.front().id();
    paint.markThumbnailDirty(layer);

    // 描くのはフレームの中、読み戻しを始めるのはその後。終わるまでフレームと poll を繰り返す
    std::optional<ppa3d::render::LayerThumbnail> thumbnail;
    constexpr int kMaxTries = 200;
    for (int i = 0; i < kMaxTries && !thumbnail; ++i) {
        static_cast<void>(scene.render());
        ppa3d::render::ThumbnailPoll poll = paint.pollThumbnails();
        if (!poll.ready.empty()) {
            thumbnail = std::move(poll.ready.front());
        }
    }
    ASSERT_TRUE(thumbnail.has_value());
    const ppa3d::render::LayerThumbnail& result = thumbnail.value_or(
        ppa3d::render::LayerThumbnail{});
    EXPECT_EQ(result.layer, layer);
    ASSERT_EQ(result.image.width, ppa3d::render::kThumbnailSize);
    ASSERT_EQ(result.image.height, ppa3d::render::kThumbnailSize);

    constexpr std::uint32_t kRow = 32;
    // 左半分は不透明な赤
    EXPECT_EQ(thumbnailTexel(result, 8, kRow), (std::array<std::uint8_t, 4>{kFull, 0, 0, kFull}));
    // 細い線は消えずに、薄い赤として残る（色は不透明度で重み付けするので、黒く濁らない）
    const auto line = thumbnailTexel(result, 48, kRow);
    EXPECT_GT(line.at(3), 0);
    EXPECT_EQ(line.at(0), kFull);
    // 線の無い所は透明
    EXPECT_EQ(thumbnailTexel(result, 56, kRow).at(3), 0);

    // 描き終われば、待っているものは無い
    EXPECT_FALSE(paint.pollThumbnails().pending);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintCompositeTest, LayerWithoutTextureHasNoThumbnail)
{
    // まだ塗っていない（テクスチャの無い）レイヤーは描かない。app は空のサムネイルを出す
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    auto& paint = scene.mesh().paintTextures();
    paint.markThumbnailDirty(document.textureSets().front().layers.front().id());
    EXPECT_TRUE(paint.pollThumbnails().pending); // 次のフレームで描くまでは待っている
    static_cast<void>(scene.render());
    const ppa3d::render::ThumbnailPoll poll = paint.pollThumbnails();
    EXPECT_TRUE(poll.ready.empty());
    EXPECT_FALSE(poll.pending);
    EXPECT_TRUE(scene.finish());
}

namespace {

/// ブレンドモードのテストの、上のレイヤーの色（sRGB）と不透明度
constexpr Texel kBlendColor{.red = 230, .green = 128, .blue = 40};
constexpr float kBlendOpacity = 0.75F;
/// 帯の高さ（5 本で 255 行。最後の 1 行は帯の外）
constexpr std::uint32_t kBandHeight = kDocumentSize / ppa3d::core::kBlendModeCount;

/// 列ごとに明るさが 0〜255 に変わる灰色（kDocumentSize 四方）
std::vector<std::byte> grayRampTexels()
{
    std::vector<std::byte> texels = solidTexels(kRed);
    for (std::uint32_t row = 0; row < kDocumentSize; ++row) {
        for (std::uint32_t column = 0; column < kDocumentSize; ++column) {
            const auto value = static_cast<std::uint8_t>(column);
            setTexel(texels,
                     (static_cast<std::size_t>(row) * kDocumentSize) + column,
                     Texel{.red = value, .green = value, .blue = value});
        }
    }
    return texels;
}

/// band 番目の帯（行）だけが kBlendColor で、ほかは透明
std::vector<std::byte> bandTexels(std::size_t band)
{
    std::vector<std::byte> texels(static_cast<std::size_t>(kDocumentSize) * kDocumentSize
                                  * kBytesPerTexel);
    const std::size_t first = band * kBandHeight;
    for (std::size_t row = first; row < first + kBandHeight; ++row) {
        for (std::uint32_t column = 0; column < kDocumentSize; ++column) {
            setTexel(texels, (row * kDocumentSize) + column, kBlendColor);
        }
    }
    return texels;
}

/// 1 成分の重ねた結果（リニア。ADR-056 の式）。source・destination もリニア
float blendChannel(ppa3d::core::BlendMode mode, float source, float destination)
{
    using ppa3d::core::BlendMode;
    const float alpha = kBlendOpacity;
    switch (mode) {
    case BlendMode::Normal:
        return (source * alpha) + (destination * (1.0F - alpha));
    case BlendMode::Multiply:
        return destination * (1.0F - alpha + (alpha * source));
    case BlendMode::Screen:
        return destination + (alpha * source * (1.0F - destination));
    case BlendMode::Overlay: {
        const float blended = destination < 0.5F
                                  ? 2.0F * source * destination
                                  : 1.0F - (2.0F * (1.0F - source) * (1.0F - destination));
        return destination + (alpha * (blended - destination));
    }
    case BlendMode::Add:
        return std::min(destination + (alpha * source), 1.0F);
    }
    return destination;
}

} // namespace

TEST(PaintCompositeTest, BlendModesMatchTheFormulasAndTheReference)
{
    // 下のレイヤーは横に明るさが変わる灰色。上に 5 枚のレイヤーを重ね、それぞれ 1 本の帯だけを
    // オレンジで塗って、帯ごとに違うブレンドモード（不透明度 0.75）にする（#92、ADR-056）
    using ppa3d::core::BlendMode;
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    ASSERT_TRUE(scene.fillLayer(document, 0, grayRampTexels()));
    for (std::size_t band = 0; band < ppa3d::core::kBlendModeCount; ++band) {
        const std::size_t index = band + 1;
        document.addLayer(0, "Band", index);
        ASSERT_TRUE(scene.fillLayer(document, index, bandTexels(band)));
        ppa3d::core::Layer& layer = document.textureSets().front().layers.at(index);
        layer.setBlendMode(static_cast<BlendMode>(band));
        layer.setOpacity(kBlendOpacity);
    }
    const std::optional<Image> composite = scene.readComposite();
    ASSERT_TRUE(composite.has_value());
    const Image& actual = composite.value_or(Image{});
    ASSERT_EQ(actual.width, kDocumentSize);

    // 帯の真ん中の行で、暗い所・オーバーレイの境目（リニア 0.5 は sRGB 188）の前後・明るい所を調べる
    const glm::vec3 source{linearFromSrgb8(kBlendColor.red),
                           linearFromSrgb8(kBlendColor.green),
                           linearFromSrgb8(kBlendColor.blue)};
    constexpr std::array<std::uint32_t, 4> kColumns{40, 150, 220, 250};
    for (std::size_t band = 0; band < ppa3d::core::kBlendModeCount; ++band) {
        const auto mode = static_cast<BlendMode>(band);
        const auto row = static_cast<std::uint32_t>((band * kBandHeight) + (kBandHeight / 2));
        for (const std::uint32_t column : kColumns) {
            const float destination = linearFromSrgb8(static_cast<std::uint8_t>(column));
            const glm::vec3 expected{blendChannel(mode, source.r, destination),
                                     blendChannel(mode, source.g, destination),
                                     blendChannel(mode, source.b, destination)};
            EXPECT_TRUE(isNear(linearAt(actual, Pixel{.column = column, .row = row}), expected))
                << "mode " << band << ", column " << column;
        }
    }
    // 帯の外は下のレイヤーのまま
    EXPECT_TRUE(isNear(linearAt(actual, Pixel{.column = 100, .row = kDocumentSize - 1}),
                       glm::vec3(linearFromSrgb8(100))));

    const std::string gpu_name = scene.gpuName();
    EXPECT_TRUE(scene.finish());
    if (ppa3d::test::updateReferenceImagesRequested()) {
        const std::filesystem::path reference = ppa3d::test::referenceImagePath(
            "paint-blend-modes");
        ASSERT_TRUE(ppa3d::test::savePng(reference, actual))
            << "cannot write " << reference.string();
        GTEST_SKIP() << "Updated the reference image with " << gpu_name << ": "
                     << reference.string();
    }
    EXPECT_TRUE(ppa3d::test::matchesReference("paint-blend-modes", actual, gpu_name));
}

TEST(PaintCompositeTest, OverlayOnlyAllocatesTheBlendSourceWhenUsed)
{
    // オーバーレイのレイヤーを隠すと、写さずに描く（写す先が無くても合成できる）。
    // 見せると写す先を作り、オーバーレイの結果になる
    using ppa3d::core::BlendMode;
    PaintScene scene;
    const glm::vec3 white = centerOf(scene.render());
    constexpr float kDark = 0.25F;
    Document document = makeDocument(glm::vec4(kDark, kDark, kDark, 1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    ASSERT_TRUE(scene.fillLayer(document, 0, solidTexels(kRed)));
    ppa3d::core::Layer& layer = document.textureSets().front().layers.front();
    layer.setBlendMode(BlendMode::Overlay);
    layer.setVisible(false);
    scene.mesh().paintTextures().markDirty(0);
    EXPECT_TRUE(isNear(centerOf(scene.render()), glm::vec3(kDark) * white.r));

    // 下が暗い（0.25 < 0.5）ので 2sd：赤は 2 × 1 × 0.25 = 0.5、緑と青は 0
    layer.setVisible(true);
    scene.mesh().paintTextures().markDirty(0);
    EXPECT_TRUE(isNear(centerOf(scene.render()), glm::vec3(0.5F, 0.0F, 0.0F) * white.r));
    EXPECT_TRUE(scene.finish());
}

namespace {

/// 2 枚の画像の、成分ごとの差の最大（8bit の段）
int largestDifference(const Image& lhs, const Image& rhs)
{
    int largest = 0;
    for (std::size_t i = 0; i < std::min(lhs.rgba.size(), rhs.rgba.size()); ++i) {
        largest = std::max(largest, std::abs(int{lhs.rgba.at(i)} - int{rhs.rgba.at(i)}));
    }
    return largest;
}

/// 1 色・不透明度 alpha（0〜255）のテクスチャ（kDocumentSize 四方）の中身
std::vector<std::byte> translucentTexels(Texel texel, std::uint8_t alpha)
{
    std::vector<std::byte> texels = solidTexels(texel);
    for (std::size_t i = 3; i < texels.size(); i += kBytesPerTexel) {
        texels.at(i) = std::byte{alpha};
    }
    return texels;
}

/// image の中央のテクセルの色（リニア）と不透明度（0〜1）
glm::vec4 centerTexel(const Image& image)
{
    const Pixel center{.column = image.width / 2, .row = image.height / 2};
    const std::size_t offset = ((static_cast<std::size_t>(center.row) * image.width) + center.column)
                               * kBytesPerTexel;
    constexpr float kMax = 255.0F;
    return {linearAt(image, center), static_cast<float>(image.rgba.at(offset + 3)) / kMax};
}

/// 結合のコマンドを実行する（render の関数を渡す）
[[nodiscard]] testing::AssertionResult mergeDown(ppa3d::core::CommandHistory& history,
                                                 Document& document,
                                                 ppa3d::render::PaintTextures& paint,
                                                 ppa3d::core::LayerId upper)
{
    if (!history.execute(std::make_unique<ppa3d::core::MergeLayerDownCommand>(
                             upper, paint.layerReleaser(), paint.layerPixelWriter()),
                         document)) {
        return testing::AssertionFailure()
               << "cannot merge layer " << static_cast<std::uint32_t>(upper);
    }
    paint.markAllDirty();
    return testing::AssertionSuccess();
}

} // namespace

TEST(PaintCompositeTest, MergingDownOntoAnOpaqueLayerKeepsTheLook)
{
    // 下が不透明なら、どのブレンドモードで結合しても、表示は変わらない（#210、ADR-064）。
    // BlendModesMatchTheFormulasAndTheReference と同じ帯を、下から順に 1 枚ずつ結合して 1 枚にする
    using ppa3d::core::BlendMode;
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    ASSERT_TRUE(scene.fillLayer(document, 0, grayRampTexels()));
    for (std::size_t band = 0; band < ppa3d::core::kBlendModeCount; ++band) {
        const std::size_t index = band + 1;
        document.addLayer(0, "Band", index);
        ASSERT_TRUE(scene.fillLayer(document, index, bandTexels(band)));
        ppa3d::core::Layer& layer = document.textureSets().front().layers.at(index);
        layer.setBlendMode(static_cast<BlendMode>(band));
        layer.setOpacity(kBlendOpacity);
    }
    const std::optional<Image> before = scene.readComposite();
    ASSERT_TRUE(before.has_value());

    auto& paint = scene.mesh().paintTextures();
    ppa3d::core::CommandHistory history;
    for (std::size_t band = 0; band < ppa3d::core::kBlendModeCount; ++band) {
        ASSERT_TRUE(
            mergeDown(history, document, paint, document.textureSets().at(0).layers.at(1).id()));
    }
    ASSERT_EQ(document.textureSets().at(0).layers.size(), 1U);
    const std::optional<Image> after = scene.readComposite();
    ASSERT_TRUE(after.has_value());
    // 結合した画素は 8bit に丸めて残すので、1 段の差は許す
    EXPECT_LE(largestDifference(before.value_or(Image{}), after.value_or(Image{})), 1);

    // 取り消すと元の 6 枚に戻り、表示も同じ
    for (std::size_t band = 0; band < ppa3d::core::kBlendModeCount; ++band) {
        ASSERT_TRUE(history.undo(document));
    }
    paint.markAllDirty();
    ASSERT_EQ(document.textureSets().at(0).layers.size(), ppa3d::core::kBlendModeCount + 1);
    const std::optional<Image> undone = scene.readComposite();
    ASSERT_TRUE(undone.has_value());
    EXPECT_EQ(largestDifference(before.value_or(Image{}), undone.value_or(Image{})), 0);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintCompositeTest, MergingTranslucentLayersFollowsSourceOver)
{
    // どちらも半透明なら、W3C の source-over の式になる（#210、ADR-064）。
    // 下：赤（不透明度 0.6）、上：青（不透明度 0.8、レイヤーの不透明度 0.5、通常）
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    constexpr std::uint8_t kLowerAlpha = 153; // 0.6
    constexpr std::uint8_t kUpperAlpha = 204; // 0.8
    ASSERT_TRUE(scene.fillLayer(document, 0, translucentTexels(kRed, kLowerAlpha)));
    const ppa3d::core::LayerId upper = document.addLayer(0, "Upper", 1);
    ASSERT_TRUE(scene.fillLayer(document, 1, translucentTexels(kBlue, kUpperAlpha)));
    constexpr float kHalf = 0.5F;
    document.findLayer(upper)->setOpacity(kHalf);

    auto& paint = scene.mesh().paintTextures();
    ppa3d::core::CommandHistory history;
    ASSERT_TRUE(mergeDown(history, document, paint, upper));
    const ppa3d::core::LayerId merged = document.textureSets().at(0).layers.front().id();
    const std::optional<Image> image = scene.readLayer(merged);
    ASSERT_TRUE(image.has_value());

    constexpr float kMax = 255.0F;
    const float source_alpha = static_cast<float>(kUpperAlpha) / kMax * kHalf;
    const float backdrop_alpha = static_cast<float>(kLowerAlpha) / kMax;
    const float alpha = source_alpha + (backdrop_alpha * (1.0F - source_alpha));
    const glm::vec3 color = ((glm::vec3(0.0F, 0.0F, 1.0F) * source_alpha)
                             + (glm::vec3(1.0F, 0.0F, 0.0F) * backdrop_alpha
                                * (1.0F - source_alpha)))
                            / alpha;
    const glm::vec4 actual = centerTexel(image.value_or(Image{}));
    EXPECT_TRUE(isNear(glm::vec3(actual), color));
    EXPECT_NEAR(actual.a, alpha, 1.0F / kMax);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintCompositeTest, MergingOntoAnUnpaintedLayerAppliesTheUpperOpacity)
{
    // 下のレイヤーにベースカラーが無ければ透明として重ねる。結果は上のレイヤーに不透明度を掛けたもの
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    const ppa3d::core::LayerId upper = document.addLayer(0, "Upper", 1);
    ASSERT_TRUE(scene.fillLayer(document, 1, solidTexels(kBlue)));
    constexpr float kQuarter = 0.25F;
    document.findLayer(upper)->setOpacity(kQuarter);

    auto& paint = scene.mesh().paintTextures();
    ppa3d::core::CommandHistory history;
    ASSERT_TRUE(mergeDown(history, document, paint, upper));
    const ppa3d::core::LayerId merged = document.textureSets().at(0).layers.front().id();
    const std::optional<Image> image = scene.readLayer(merged);
    ASSERT_TRUE(image.has_value());
    const glm::vec4 actual = centerTexel(image.value_or(Image{}));
    EXPECT_TRUE(isNear(glm::vec3(actual), glm::vec3(0.0F, 0.0F, 1.0F)));
    EXPECT_NEAR(actual.a, kQuarter, 1.0F / 255.0F);
    EXPECT_TRUE(scene.finish());
}

namespace {

/// RG8・RG16 のテクセル：値と不透明度（0〜1）
struct ValueTexel
{
    float value = 0.0F;
    float alpha = 1.0F;
};

/// 16bit の値の下位のバイトを取り出す印と、上位のバイトまでのビット数
constexpr unsigned kLowByte = 0xFFU;
constexpr unsigned kByteBits = 8U;

/// texel を並べた RG8 のテクスチャ（kDocumentSize 四方。ADR-069）
std::vector<std::byte> valueTexels8(ValueTexel texel)
{
    constexpr float kMax = 255.0F;
    constexpr std::size_t kCount = static_cast<std::size_t>(kDocumentSize) * kDocumentSize;
    std::vector<std::byte> texels(kCount * 2);
    for (std::size_t i = 0; i < kCount; ++i) {
        texels.at(i * 2) = static_cast<std::byte>(std::lround(texel.value * kMax));
        texels.at((i * 2) + 1) = static_cast<std::byte>(std::lround(texel.alpha * kMax));
    }
    return texels;
}

/// texel を並べた RG16 のテクスチャ（リトルエンディアン）
std::vector<std::byte> valueTexels16(ValueTexel texel)
{
    constexpr float kMax = 65535.0F;
    constexpr std::size_t kCount = static_cast<std::size_t>(kDocumentSize) * kDocumentSize;
    std::vector<std::byte> texels(kCount * 4);
    const auto put = [&texels](std::size_t offset, float unit) {
        const auto bits = static_cast<std::uint16_t>(std::lround(unit * kMax));
        texels.at(offset) = static_cast<std::byte>(bits & kLowByte);
        texels.at(offset + 1) = static_cast<std::byte>(bits >> kByteBits);
    };
    for (std::size_t i = 0; i < kCount; ++i) {
        put(i * 4, texel.value);
        put((i * 4) + 2, texel.alpha);
    }
    return texels;
}

/// 読み戻した RG8・RG16 のテクスチャの中央の値と不透明度（0〜1）
glm::vec2 centerValue(const Image& image, Channel channel)
{
    const std::size_t center = (static_cast<std::size_t>(image.height / 2) * image.width)
                               + (image.width / 2);
    if (ppa3d::core::channelFormat(channel) == ppa3d::core::ChannelFormat::Rg16Unorm) {
        constexpr float kMax = 65535.0F;
        const auto read16 = [&image](std::size_t offset) {
            const unsigned low = image.rgba.at(offset);
            const unsigned high = image.rgba.at(offset + 1);
            return static_cast<float>(low | (high << kByteBits)) / kMax;
        };
        return {read16(center * 4), read16((center * 4) + 2)};
    }
    constexpr float kMax = 255.0F;
    return {static_cast<float>(image.rgba.at(center * 2)) / kMax,
            static_cast<float>(image.rgba.at((center * 2) + 1)) / kMax};
}

} // namespace

TEST(PaintCompositeTest, MergingValueChannelsFollowsSourceOver)
{
    // ラフネス（RG8）と高さ（RG16）も、値と不透明度で source-over の式で結合する（ADR-069）。
    // 下：値 0.2・不透明度 0.6、上：値 0.9・不透明度 0.8、上のレイヤーの不透明度 0.5、通常
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    constexpr float kLowerValue = 0.2F;
    constexpr float kLowerAlpha = 0.6F;
    constexpr float kUpperValue = 0.9F;
    constexpr float kUpperAlpha = 0.8F;
    ASSERT_TRUE(scene.fillLayer(document,
                                0,
                                valueTexels8({.value = kLowerValue, .alpha = kLowerAlpha}),
                                Channel::Roughness));
    ASSERT_TRUE(scene.fillLayer(document,
                                0,
                                valueTexels16({.value = kLowerValue, .alpha = kLowerAlpha}),
                                Channel::Height));
    const ppa3d::core::LayerId upper = document.addLayer(0, "Upper", 1);
    ASSERT_TRUE(scene.fillLayer(document,
                                1,
                                valueTexels8({.value = kUpperValue, .alpha = kUpperAlpha}),
                                Channel::Roughness));
    ASSERT_TRUE(scene.fillLayer(document,
                                1,
                                valueTexels16({.value = kUpperValue, .alpha = kUpperAlpha}),
                                Channel::Height));
    constexpr float kHalf = 0.5F;
    document.findLayer(upper)->setOpacity(kHalf);

    auto& paint = scene.mesh().paintTextures();
    ppa3d::core::CommandHistory history;
    ASSERT_TRUE(mergeDown(history, document, paint, upper));
    const ppa3d::core::LayerId merged = document.textureSets().at(0).layers.front().id();
    const float source_alpha = kUpperAlpha * kHalf;
    const float alpha = source_alpha + (kLowerAlpha * (1.0F - source_alpha));
    const float value = ((kUpperValue * source_alpha)
                         + (kLowerValue * kLowerAlpha * (1.0F - source_alpha)))
                        / alpha;
    for (const auto& [channel, tolerance] : {std::pair{Channel::Roughness, 1.5F / 255.0F},
                                             std::pair{Channel::Height, 1.0F / 4096.0F}}) {
        SCOPED_TRACE(std::string(ppa3d::core::channelName(channel)));
        const std::optional<Image> image = scene.readLayer(merged, channel);
        ASSERT_TRUE(image.has_value());
        const glm::vec2 actual = centerValue(image.value_or(Image{}), channel);
        EXPECT_NEAR(actual.x, value, tolerance);
        EXPECT_NEAR(actual.y, alpha, tolerance);
    }
    // ベースカラーはどちらも持たないので作らない
    EXPECT_FALSE(paint.layerTexture(merged, Channel::BaseColor).valid());
    EXPECT_TRUE(scene.finish());
}

TEST(PaintCompositeTest, MergingValueChannelsUsesTheBlendMode)
{
    // 下が不透明なら、値にも重ね方の式を使う。乗算：0.5 × 0.4 ＝ 0.2。
    // 上だけが持つチャンネル（メタリック）は、上の不透明度を掛けて残す
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    constexpr float kLowerValue = 0.5F;
    constexpr float kUpperValue = 0.4F;
    ASSERT_TRUE(scene.fillLayer(document,
                                0,
                                valueTexels16({.value = kLowerValue, .alpha = 1.0F}),
                                Channel::Height));
    const ppa3d::core::LayerId upper = document.addLayer(0, "Upper", 1);
    ASSERT_TRUE(scene.fillLayer(document,
                                1,
                                valueTexels16({.value = kUpperValue, .alpha = 1.0F}),
                                Channel::Height));
    ASSERT_TRUE(scene.fillLayer(document,
                                1,
                                valueTexels8({.value = 1.0F, .alpha = 1.0F}),
                                Channel::Metallic));
    constexpr float kQuarter = 0.25F;
    document.findLayer(upper)->setBlendMode(ppa3d::core::BlendMode::Multiply);

    auto& paint = scene.mesh().paintTextures();
    ppa3d::core::CommandHistory history;
    ASSERT_TRUE(mergeDown(history, document, paint, upper));
    const ppa3d::core::LayerId merged = document.textureSets().at(0).layers.front().id();
    const std::optional<Image> height = scene.readLayer(merged, Channel::Height);
    ASSERT_TRUE(height.has_value());
    const glm::vec2 height_value = centerValue(height.value_or(Image{}), Channel::Height);
    EXPECT_NEAR(height_value.x, kLowerValue * kUpperValue, 1.0F / 4096.0F);
    EXPECT_NEAR(height_value.y, 1.0F, 1.0F / 4096.0F);

    // 取り消して不透明度を変え、上だけが持つメタリックを確かめる
    ASSERT_TRUE(history.undo(document));
    document.findLayer(upper)->setOpacity(kQuarter);
    ASSERT_TRUE(mergeDown(history, document, paint, upper));
    const ppa3d::core::LayerId again = document.textureSets().at(0).layers.front().id();
    const std::optional<Image> metallic = scene.readLayer(again, Channel::Metallic);
    ASSERT_TRUE(metallic.has_value());
    const glm::vec2 metallic_value = centerValue(metallic.value_or(Image{}), Channel::Metallic);
    EXPECT_NEAR(metallic_value.x, 1.0F, 1.0F / 255.0F);
    EXPECT_NEAR(metallic_value.y, kQuarter, 1.0F / 255.0F);
    EXPECT_TRUE(scene.finish());
}

namespace {

/// 合成の値の比較の余裕。8bit は 1 段と GPU ごとの丸め、16bit はそれより細かい
constexpr float kValueTolerance8 = 2.0F / 255.0F;
constexpr float kValueTolerance16 = 1.0F / 1024.0F;

/// 読み戻した RGBA8（UNORM）の中央のテクセルの成分（0〜255）
std::array<int, 4> centerBytes(const Image& image)
{
    const std::size_t offset = ((static_cast<std::size_t>(image.height / 2) * image.width)
                                + (image.width / 2))
                               * kBytesPerTexel;
    return {image.rgba.at(offset),
            image.rgba.at(offset + 1),
            image.rgba.at(offset + 2),
            image.rgba.at(offset + 3)};
}

/// ドキュメントのテクスチャセット 0 のベースの値を変える（setDocument の前に呼ぶ）
void setBaseValue(Document& document, Channel channel, const glm::vec4& value)
{
    document.textureSets().front().baseValues.at(ppa3d::core::channelIndex(channel)) = value;
}

} // namespace

TEST(PaintCompositeTest, ChannelCompositesStayOneTexelUntilALayerHasTheChannel)
{
    // チャンネルごとの合成（#105、ADR-071）。ベースカラー以外は、どのレイヤーも確保していなければ
    // ベースの値の 1×1 のまま（オンボード GPU のメモリを使わない）。確保したら、ドキュメントの大きさで作り直す
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    const std::optional<Image> base_color = scene.readChannelComposite(Channel::BaseColor);
    ASSERT_TRUE(base_color.has_value());
    EXPECT_EQ(base_color.value_or(Image{}).width, kDocumentSize);

    const std::optional<Image> roughness = scene.readChannelComposite(Channel::Roughness);
    ASSERT_TRUE(roughness.has_value());
    EXPECT_EQ(roughness.value_or(Image{}).width, 1U);
    constexpr float kMiddle = 0.5F; // 既定のラフネスと高さ（ADR-039）
    EXPECT_NEAR(centerValue(roughness.value_or(Image{}), Channel::Roughness).x,
                kMiddle,
                kValueTolerance8);
    const std::optional<Image> height = scene.readChannelComposite(Channel::Height);
    ASSERT_TRUE(height.has_value());
    EXPECT_EQ(height.value_or(Image{}).width, 1U);
    EXPECT_NEAR(centerValue(height.value_or(Image{}), Channel::Height).x,
                kMiddle,
                kValueTolerance16);
    // 平らな法線 (0.5, 0.5, 1)
    const std::optional<Image> normal = scene.readChannelComposite(Channel::Normal);
    ASSERT_TRUE(normal.has_value());
    EXPECT_EQ(normal.value_or(Image{}).width, 1U);
    const std::array<int, 4> flat = centerBytes(normal.value_or(Image{}));
    EXPECT_NEAR(flat.at(0), 128, 1);
    EXPECT_NEAR(flat.at(1), 128, 1);
    EXPECT_EQ(flat.at(2), kFull);

    constexpr float kRoughness = 0.3F;
    ASSERT_TRUE(scene.fillLayer(document,
                                0,
                                valueTexels8({.value = kRoughness, .alpha = 1.0F}),
                                Channel::Roughness));
    const std::optional<Image> grown = scene.readChannelComposite(Channel::Roughness);
    ASSERT_TRUE(grown.has_value());
    EXPECT_EQ(grown.value_or(Image{}).width, kDocumentSize);
    EXPECT_NEAR(centerValue(grown.value_or(Image{}), Channel::Roughness).x,
                kRoughness,
                kValueTolerance8);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintCompositeTest, ValueChannelsAreCompositedWithOpacityAndBlendMode)
{
    // ラフネス（RG8）と高さ（RG16）も、ベースの値から始めてレイヤーの値を不透明度で重ねる（ADR-071）。
    // 下：値 0.2・不透明度 0.6、上：値 0.9・不透明度 0.8・レイヤーの不透明度 0.5。
    // 上を乗算にしてから通常に戻す。隠したレイヤーのメタリックは重ねない
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    constexpr float kBaseRoughness = 0.25F;
    setBaseValue(document, Channel::Roughness, glm::vec4(kBaseRoughness, 0.0F, 0.0F, 1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    constexpr float kLowerValue = 0.2F;
    constexpr float kLowerAlpha = 0.6F;
    constexpr float kUpperValue = 0.9F;
    constexpr float kUpperAlpha = 0.8F;
    constexpr float kHalf = 0.5F;
    for (const std::size_t index : {std::size_t{0}, std::size_t{1}}) {
        const ValueTexel texel = index == 0
                                     ? ValueTexel{.value = kLowerValue, .alpha = kLowerAlpha}
                                     : ValueTexel{.value = kUpperValue, .alpha = kUpperAlpha};
        if (index == 1) {
            static_cast<void>(document.addLayer(0, "Upper", 1));
        }
        ASSERT_TRUE(scene.fillLayer(document, index, valueTexels8(texel), Channel::Roughness));
        ASSERT_TRUE(scene.fillLayer(document, index, valueTexels16(texel), Channel::Height));
    }
    const ppa3d::core::LayerId hidden = document.addLayer(0, "Hidden", 2);
    ASSERT_TRUE(scene.fillLayer(document, 2, valueTexels8({.value = 1.0F}), Channel::Metallic));
    document.findLayer(hidden)->setVisible(false);
    // レイヤーを足すと並びが動くので、足し終えてから参照を取る
    ppa3d::core::Layer& upper = document.textureSets().front().layers.at(1);
    upper.setOpacity(kHalf);
    // レイヤーの重ね方は、ラフネスにも高さにも効く
    upper.setBlendMode(ppa3d::core::BlendMode::Multiply);
    scene.mesh().paintTextures().markDirty(0);

    const float upper_alpha = kUpperAlpha * kHalf;
    const float lower_roughness = (kLowerValue * kLowerAlpha)
                                  + (kBaseRoughness * (1.0F - kLowerAlpha));
    const float multiplied_roughness = lower_roughness
                                       * ((1.0F - upper_alpha) + (kUpperValue * upper_alpha));
    const std::optional<Image> roughness = scene.readChannelComposite(Channel::Roughness);
    ASSERT_TRUE(roughness.has_value());
    EXPECT_NEAR(centerValue(roughness.value_or(Image{}), Channel::Roughness).x,
                multiplied_roughness,
                kValueTolerance8);
    constexpr float kBaseHeight = 0.5F;
    const float lower_height = (kLowerValue * kLowerAlpha) + (kBaseHeight * (1.0F - kLowerAlpha));
    const std::optional<Image> height = scene.readChannelComposite(Channel::Height);
    ASSERT_TRUE(height.has_value());
    EXPECT_NEAR(centerValue(height.value_or(Image{}), Channel::Height).x,
                lower_height * ((1.0F - upper_alpha) + (kUpperValue * upper_alpha)),
                kValueTolerance16);

    // 通常に戻すと、source-over の式になる
    upper.setBlendMode(ppa3d::core::BlendMode::Normal);
    scene.mesh().paintTextures().markDirty(0);
    const std::optional<Image> normal_blend = scene.readChannelComposite(Channel::Roughness);
    ASSERT_TRUE(normal_blend.has_value());
    EXPECT_NEAR(centerValue(normal_blend.value_or(Image{}), Channel::Roughness).x,
                (kUpperValue * upper_alpha) + (lower_roughness * (1.0F - upper_alpha)),
                kValueTolerance8);

    // 隠したレイヤーにしかないメタリックは、ベースの値（0）のまま
    const std::optional<Image> metallic = scene.readChannelComposite(Channel::Metallic);
    ASSERT_TRUE(metallic.has_value());
    EXPECT_NEAR(centerValue(metallic.value_or(Image{}), Channel::Metallic).x,
                0.0F,
                kValueTolerance8);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintCompositeTest, OverlayWorksOnValueChannels)
{
    // オーバーレイは、直前までの合成結果をチャンネルの形式で写して読む（ADR-056、ADR-071）。
    // 下が 0.25（< 0.5）なので 2sd：2 × 0.6 × 0.25 = 0.3
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    constexpr float kBase = 0.25F;
    setBaseValue(document, Channel::Roughness, glm::vec4(kBase, 0.0F, 0.0F, 1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    constexpr float kValue = 0.6F;
    ASSERT_TRUE(scene.fillLayer(document, 0, valueTexels8({.value = kValue}), Channel::Roughness));
    document.textureSets().front().layers.front().setBlendMode(ppa3d::core::BlendMode::Overlay);
    scene.mesh().paintTextures().markDirty(0);
    const std::optional<Image> roughness = scene.readChannelComposite(Channel::Roughness);
    ASSERT_TRUE(roughness.has_value());
    EXPECT_NEAR(centerValue(roughness.value_or(Image{}), Channel::Roughness).x,
                2.0F * kValue * kBase,
                kValueTolerance8);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintCompositeTest, LowestNormalLayerIsKeptAsIs)
{
    // 一番下の法線のレイヤーは、レイヤーの重ね方にかかわらず、そのまま合成になる（ADR-013、ADR-075）
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    constexpr Texel kTilted{.red = 200, .green = 100, .blue = kFull};
    ASSERT_TRUE(scene.fillLayer(document, 0, solidTexels(kTilted), Channel::Normal));
    document.textureSets().front().layers.front().setBlendMode(ppa3d::core::BlendMode::Multiply);
    scene.mesh().paintTextures().markDirty(0);
    const std::optional<Image> normal = scene.readChannelComposite(Channel::Normal);
    ASSERT_TRUE(normal.has_value());
    EXPECT_EQ(centerBytes(normal.value_or(Image{})),
              (std::array<int, 4>{kTilted.red, kTilted.green, kTilted.blue, kFull}));
    EXPECT_TRUE(scene.finish());
}

namespace {

/// direction（度。0 が右、90 が上）へ tilt（度）傾いた法線の、8bit のテクセル
Texel normalTexel(float direction, float tilt)
{
    constexpr float kMax = 255.0F;
    const glm::vec3 packed = ppa3d::core::packNormal(
                                 ppa3d::core::tangentNormal({.direction = direction, .tilt = tilt}))
                             * kMax;
    return Texel{.red = static_cast<std::uint8_t>(std::lround(packed.x)),
                 .green = static_cast<std::uint8_t>(std::lround(packed.y)),
                 .blue = static_cast<std::uint8_t>(std::lround(packed.z))};
}

/// image の中央のテクセルが expected と、成分ごとに tolerance 段まで同じか
testing::AssertionResult normalIsNear(const std::optional<Image>& image,
                                      Texel expected,
                                      int tolerance = 1)
{
    if (!image) {
        return testing::AssertionFailure() << "cannot read the image";
    }
    const std::array<int, 4> actual = centerBytes(*image);
    const std::array<int, 3> wanted{expected.red, expected.green, expected.blue};
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        if (std::abs(actual.at(i) - wanted.at(i)) > tolerance) {
            return testing::AssertionFailure()
                   << "(" << actual.at(0) << ", " << actual.at(1) << ", " << actual.at(2)
                   << "), expected (" << wanted.at(0) << ", " << wanted.at(1) << ", "
                   << wanted.at(2) << ")";
        }
    }
    return testing::AssertionSuccess();
}

} // namespace

TEST(PaintCompositeTest, UpperNormalsAreReoriented)
{
    // 上の法線は、下の法線の面に合わせて傾く（Reoriented Normal Mapping。ADR-075）。
    // 同じ向きなら角度の足し算（30° + 30° = 60°）、反対の向きなら打ち消し合って平らになる
    constexpr float kTilt = 30.0F;
    constexpr float kLeft = 180.0F;
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    ASSERT_TRUE(
        scene.fillLayer(document, 0, solidTexels(normalTexel(0.0F, kTilt)), Channel::Normal));
    const ppa3d::core::LayerId upper = document.addLayer(0, "Upper", 1);
    ASSERT_TRUE(
        scene.fillLayer(document, 1, solidTexels(normalTexel(0.0F, kTilt)), Channel::Normal));
    EXPECT_TRUE(
        normalIsNear(scene.readChannelComposite(Channel::Normal), normalTexel(0.0F, 2.0F * kTilt)));
    // レイヤーの重ね方は効かない
    document.findLayer(upper)->setBlendMode(ppa3d::core::BlendMode::Multiply);
    scene.mesh().paintTextures().markDirty(0);
    EXPECT_TRUE(
        normalIsNear(scene.readChannelComposite(Channel::Normal), normalTexel(0.0F, 2.0F * kTilt)));

    ASSERT_TRUE(
        scene.fillLayer(document, 1, solidTexels(normalTexel(kLeft, kTilt)), Channel::Normal));
    EXPECT_TRUE(normalIsNear(scene.readChannelComposite(Channel::Normal), normalTexel(0.0F, 0.0F)));

    // 上が平らなら、下がそのまま残る
    ASSERT_TRUE(scene.fillLayer(document, 1, solidTexels(normalTexel(0.0F, 0.0F)), Channel::Normal));
    EXPECT_TRUE(normalIsNear(scene.readChannelComposite(Channel::Normal), normalTexel(0.0F, kTilt)));
    EXPECT_TRUE(scene.finish());
}

TEST(PaintCompositeTest, NormalOpacityFadesToFlat)
{
    // 不透明度は、平らな法線との補間（ADR-013）。45° を 50% にすると atan(sin45 / (1 + cos45)) = 22.5°。
    // 一番下のレイヤーでも、その上のレイヤーでも同じ
    constexpr float kTilt = 45.0F;
    constexpr float kUp = 90.0F;
    constexpr float kHalf = 0.5F;
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    ASSERT_TRUE(scene.fillLayer(document, 0, solidTexels(normalTexel(0.0F, 0.0F)), Channel::Normal));
    const ppa3d::core::LayerId upper = document.addLayer(0, "Upper", 1);
    ASSERT_TRUE(scene.fillLayer(document, 1, solidTexels(normalTexel(kUp, kTilt)), Channel::Normal));
    document.findLayer(upper)->setOpacity(kHalf);
    EXPECT_TRUE(
        normalIsNear(scene.readChannelComposite(Channel::Normal), normalTexel(kUp, kTilt * kHalf)));
    // 下を隠すと上が一番下になる。合成のテクスチャの値は長さが 1 でないので、向きをそろえる表示で比べる
    document.textureSets().front().layers.front().setVisible(false);
    document.textureSets().front().heightStrength = 0.0F;
    scene.mesh().paintTextures().markDirty(0);
    EXPECT_TRUE(
        normalIsNear(scene.renderChannel(Channel::Normal), normalTexel(kUp, kTilt * kHalf), 2));
    EXPECT_TRUE(scene.finish());
}

TEST(PaintCompositeTest, MergingNormalsKeepsTheLook)
{
    // 半透明の法線どうしを結合しても、表示は変わらない（ADR-075）
    constexpr float kLowerTilt = 40.0F;
    constexpr float kUpperTilt = 60.0F;
    constexpr float kUp = 90.0F;
    constexpr float kOpacity = 0.7F;
    constexpr std::uint8_t kAlpha = 153; // 0.6
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    ASSERT_TRUE(scene.fillLayer(document,
                                0,
                                translucentTexels(normalTexel(0.0F, kLowerTilt), kAlpha),
                                Channel::Normal));
    const ppa3d::core::LayerId upper = document.addLayer(0, "Upper", 1);
    ASSERT_TRUE(scene.fillLayer(document,
                                1,
                                translucentTexels(normalTexel(kUp, kUpperTilt), kAlpha),
                                Channel::Normal));
    document.findLayer(upper)->setOpacity(kOpacity);
    document.findLayer(upper)->setBlendMode(ppa3d::core::BlendMode::Multiply);
    const std::array<int, 4> before = centerBytes(scene.renderChannel(Channel::Normal));

    auto& paint = scene.mesh().paintTextures();
    ppa3d::core::CommandHistory history;
    ASSERT_TRUE(mergeDown(history, document, paint, upper));
    ASSERT_EQ(document.textureSets().at(0).layers.size(), 1U);
    const std::array<int, 4> after = centerBytes(scene.renderChannel(Channel::Normal));
    for (std::size_t i = 0; i < 3; ++i) {
        EXPECT_NEAR(after.at(i), before.at(i), 2) << "component " << i;
    }
    EXPECT_TRUE(scene.finish());
}

TEST(PaintCompositeTest, MergingNormalsOntoAnUnpaintedLayerKeepsTheOpacity)
{
    // 片方だけを塗ってあれば、その法線と不透明度をそのまま残す（ADR-075）
    constexpr float kTilt = 50.0F;
    constexpr float kQuarter = 0.25F;
    constexpr int kQuarterByte = 64;
    const Texel tilted = normalTexel(0.0F, kTilt);
    PaintScene scene;
    Document document = makeDocument(glm::vec4(1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    const ppa3d::core::LayerId upper = document.addLayer(0, "Upper", 1);
    ASSERT_TRUE(scene.fillLayer(document, 1, solidTexels(tilted), Channel::Normal));
    document.findLayer(upper)->setOpacity(kQuarter);
    ppa3d::core::CommandHistory history;
    ASSERT_TRUE(mergeDown(history, document, scene.mesh().paintTextures(), upper));
    const std::optional<Image> merged
        = scene.readLayer(document.textureSets().at(0).layers.front().id(), Channel::Normal);
    EXPECT_TRUE(normalIsNear(merged, tilted, 0));
    EXPECT_NEAR(centerBytes(merged.value_or(Image{})).at(3), kQuarterByte, 1);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintCompositeTest, SingleChannelViewsShowTheStoredValues)
{
    // 1 チャンネルの表示（#105、F-27、ADR-071）は陰を付けず、テクスチャの値がそのまま画面の値になる。
    // ラフネス 0.4 は 102 の灰色、平らな法線は (128, 128, 255)、ベースカラーは陰の無い色
    PaintScene scene;
    constexpr float kDark = 0.25F;
    Document document = makeDocument(glm::vec4(kDark, kDark, kDark, 1.0F));
    ASSERT_TRUE(scene.mesh().setDocument(&document));
    constexpr float kRoughness = 0.4F;
    ASSERT_TRUE(
        scene.fillLayer(document, 0, valueTexels8({.value = kRoughness}), Channel::Roughness));

    constexpr int kRoughnessByte = 102; // 0.4 × 255
    const std::array<int, 4> roughness = centerBytes(scene.renderChannel(Channel::Roughness));
    for (int i = 0; i < 3; ++i) {
        EXPECT_NEAR(roughness.at(i), kRoughnessByte, 1) << "component " << i;
    }
    const std::array<int, 4> metallic = centerBytes(scene.renderChannel(Channel::Metallic));
    EXPECT_EQ(metallic.at(0), 0);
    const std::array<int, 4> normal = centerBytes(scene.renderChannel(Channel::Normal));
    EXPECT_NEAR(normal.at(0), 128, 2);
    EXPECT_NEAR(normal.at(1), 128, 2);
    EXPECT_EQ(normal.at(2), kFull);
    const std::array<int, 4> height = centerBytes(scene.renderChannel(Channel::Height));
    EXPECT_NEAR(height.at(0), 128, 2);
    EXPECT_TRUE(centerIsNear(scene.renderChannel(Channel::BaseColor), 2, glm::vec3(kDark)));
    EXPECT_TRUE(scene.finish());
}
