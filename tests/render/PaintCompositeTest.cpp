// 表示用の合成（#81、ADR-043）。ドキュメントのベースの値から始めてレイヤーを重ねた合成のテクスチャを、
//   メッシュが UV で読んで描くことを、オフスクリーンに描いた画素で確かめる。
//   実際の GPU を使うので gpu ラベル（CI では lavapipe で実行する。ADR-031）。
//
//   正方形（xy 平面、+Z 向き、UV は全体で 0〜1）を +Z の側から見る。
//   同じカメラで白いマテリアル（ドキュメントなし）を描いた画素を「白の明るさ」とし、
//   合成の色 × 白の明るさ になるかを見る（ライティングの式に依存しない）

#include "core/Camera.h"
#include "core/Channel.h"
#include "core/Command.h"
#include "core/Document.h"
#include "core/LayerCommands.h"
#include "core/Log.h"
#include "core/Mesh.h"
#include "core/NewDocument.h"
#include "render/Image.h"
#include "render/LayerThumbnails.h"
#include "render/MeshRenderer.h"
#include "render/OffscreenRenderer.h"
#include "render/PaintTextures.h"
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
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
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
    texels[offset] = std::byte{texel.red};
    texels[offset + 1] = std::byte{texel.green};
    texels[offset + 2] = std::byte{texel.blue};
    texels[offset + 3] = std::byte{kFull};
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
        return m_offscreen->render(*m_mesh, kBackground, camera);
    }

    /// テクスチャセット 0 の layer_index 番目のレイヤーのベースカラーを確保し、texels を入れる
    [[nodiscard]] testing::AssertionResult fillLayer(Document& document,
                                                     std::size_t layer_index,
                                                     std::span<const std::byte> texels)
    {
        ppa3d::core::Layer& layer = document.textureSets().front().layers.at(layer_index);
        layer.allocate(Channel::BaseColor);
        const ppa3d::rhi::TextureHandle texture
            = m_mesh->paintTextures().ensureLayerTexture(layer.id(), Channel::BaseColor);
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
    EXPECT_GT(line[3], 0);
    EXPECT_EQ(line[0], kFull);
    // 線の無い所は透明
    EXPECT_EQ(thumbnailTexel(result, 56, kRow)[3], 0);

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
