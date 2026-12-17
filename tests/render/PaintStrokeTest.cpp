// 深度パスと投影スタンプ（#82、ADR-009、ADR-044）。ストロークをオフスクリーンの描画に載せて塗り、
//   塗った結果を、描いた画素（合成のテクスチャをメッシュが UV で読んだもの）で確かめる。
//   実際の GPU を使うので gpu ラベル（CI では lavapipe で実行する。ADR-031）。
//
//   ライティングの式に依存しないよう、ベースカラーだけの陰の無い表示（#105、ADR-071）で描き、
//   色は「赤 ÷ 緑」などの比で見る（白い所は 1、赤く塗った所は大きい）。PBR の鏡面反射（#106）は
//   色に関係なく白を足すので、陰を付けた表示では比が変わる

#include "core/Brush.h"
#include "core/Camera.h"
#include "core/Channel.h"
#include "core/Document.h"
#include "core/LayerCommands.h"
#include "core/Log.h"
#include "core/Mesh.h"
#include "core/NewDocument.h"
#include "core/Primitives.h"
#include "io/ProjectJson.h"
#include "io/ProjectReader.h"
#include "io/ProjectWriter.h"
#include "render/Image.h"
#include "render/MeshRenderer.h"
#include "render/OffscreenRenderer.h"
#include "render/ReferenceImage.h"
#include "rhi/Types.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using ppa3d::core::BrushStamp;
using ppa3d::core::Camera;
using ppa3d::core::Channel;
using ppa3d::core::Document;
using ppa3d::core::LogSession;
using ppa3d::core::Model;
using ppa3d::core::StrokeFrame;
using ppa3d::render::CompositeRead;
using ppa3d::render::MeshRenderer;
using ppa3d::rhi::ReadbackStatus;
using ppa3d::rhi::vk::Device;
using ppa3d::rhi::vk::DeviceDesc;
using ppa3d::rhi::vk::Instance;
using ppa3d::test::describe;
using ppa3d::test::Image;
using ppa3d::test::kReferenceClearColor;
using ppa3d::test::LogCapture;
using ppa3d::test::LogEntry;
using ppa3d::test::matchesReference;
using ppa3d::test::OffscreenDesc;
using ppa3d::test::OffscreenRenderer;
using ppa3d::test::referenceImagePath;
using ppa3d::test::savePng;
using ppa3d::test::updateReferenceImagesRequested;

constexpr OffscreenDesc kOffscreen{.width = 256, .height = 256};
constexpr std::uint32_t kBytesPerTexel = 4;
constexpr glm::vec3 kRed{1.0F, 0.0F, 0.0F};
/// 「赤く塗った」とみなす 赤 ÷ 緑 の下限と、「塗っていない（白）」とみなす上限
constexpr float kPaintedRatio = 10.0F;
constexpr float kUnpaintedRatio = 1.1F;
/// 何もかも覆う大きなスタンプの半径（物理ピクセル）
constexpr float kHugeRadius = 1000.0F;
/// 正方形の一辺の既定値（原点を中心に −1〜1）
constexpr float kQuadSize = 2.0F;
constexpr float kHalf = 0.5F;

/// 1 枚の正方形（+Z 向き、中心 center、一辺 size）を model に足す。UV は uv_min〜uv_max
struct QuadDesc
{
    glm::vec3 center{0.0F};
    float size = kQuadSize;
    glm::vec2 uvMin{0.0F};
    glm::vec2 uvMax{1.0F};
    std::uint32_t materialIndex = 0;
};

void addQuad(Model& model, const QuadDesc& quad)
{
    auto& mesh = model.mesh;
    const auto first_vertex = static_cast<std::uint32_t>(mesh.positions.size());
    const auto first_index = static_cast<std::uint32_t>(mesh.indices.size());
    const float half = quad.size / 2.0F;
    mesh.positions.push_back(quad.center + glm::vec3(-half, -half, 0.0F));
    mesh.positions.push_back(quad.center + glm::vec3(half, -half, 0.0F));
    mesh.positions.push_back(quad.center + glm::vec3(half, half, 0.0F));
    mesh.positions.push_back(quad.center + glm::vec3(-half, half, 0.0F));
    for (int i = 0; i < 4; ++i) {
        mesh.normals.emplace_back(0.0F, 0.0F, 1.0F);
    }
    mesh.uvs.emplace_back(quad.uvMin.x, quad.uvMax.y);
    mesh.uvs.emplace_back(quad.uvMax.x, quad.uvMax.y);
    mesh.uvs.emplace_back(quad.uvMax.x, quad.uvMin.y);
    mesh.uvs.emplace_back(quad.uvMin.x, quad.uvMin.y);
    for (const std::uint32_t index : {0U, 1U, 2U, 0U, 2U, 3U}) {
        mesh.indices.push_back(first_vertex + index);
    }
    constexpr std::uint32_t kQuadIndexCount = 6;
    mesh.submeshes.push_back(ppa3d::core::Submesh{.firstIndex = first_index,
                                                  .indexCount = kQuadIndexCount,
                                                  .materialIndex = quad.materialIndex});
}

/// 白いマテリアルを count 個
std::vector<ppa3d::core::Material> whiteMaterials(std::size_t count)
{
    std::vector<ppa3d::core::Material> materials;
    materials.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        materials.push_back(ppa3d::core::Material{.name = "White " + std::to_string(i),
                                                  .baseColor = glm::vec4(1.0F)});
    }
    return materials;
}

/// 原点を中心にした一辺 2 の正方形（+Z 向き）
Model makeQuad()
{
    Model model;
    addQuad(model, QuadDesc{});
    model.materials = whiteMaterials(1);
    return model;
}

/// makeOccludedQuad の手前の正方形の位置と一辺
constexpr glm::vec3 kOccluderCenter{0.0F, 0.0F, kHalf};
constexpr float kOccluderSize = 0.6F;

/// 後ろの大きな正方形（z = 0、マテリアル 0）と、その手前の小さな正方形（z = 0.5、マテリアル 1）。
/// どちらも塗れる（UV は左半分と右半分）
Model makeOccludedQuad()
{
    Model model;
    addQuad(model, QuadDesc{.uvMax = glm::vec2(kHalf, 1.0F)});
    addQuad(model,
            QuadDesc{.center = kOccluderCenter,
                     .size = kOccluderSize,
                     .uvMin = glm::vec2(kHalf, 0.0F),
                     .uvMax = glm::vec2(1.0F, 1.0F),
                     .materialIndex = 1});
    model.materials = whiteMaterials(2);
    return model;
}

/// x = 0 の辺でつながる 2 枚の正方形（+Z 向き、一辺 1、同じマテリアル）。
/// UV は左の正方形が left_uv、右が right_uv（x：左端、y：右端。縦は 0.25〜0.75）に分かれていて、x = 0 が継ぎ目になる
Model makeSeamQuads(const glm::vec2& left_uv, const glm::vec2& right_uv)
{
    constexpr float kUvTop = 0.25F;
    constexpr float kUvBottom = 0.75F;
    Model model;
    addQuad(model,
            QuadDesc{.center = glm::vec3(-kHalf, 0.0F, 0.0F),
                     .size = 1.0F,
                     .uvMin = glm::vec2(left_uv.x, kUvTop),
                     .uvMax = glm::vec2(left_uv.y, kUvBottom)});
    addQuad(model,
            QuadDesc{.center = glm::vec3(kHalf, 0.0F, 0.0F),
                     .size = 1.0F,
                     .uvMin = glm::vec2(right_uv.x, kUvTop),
                     .uvMax = glm::vec2(right_uv.y, kUvBottom)});
    model.materials = whiteMaterials(1);
    return model;
}

/// テクセルの境目に合わない UV（継ぎ目の両側で、縁のテクセルの一部だけがアイランドに入る）
constexpr glm::vec2 kLeftIsland{0.101F, 0.401F};
constexpr glm::vec2 kRightIsland{0.603F, 0.903F};

/// model のマテリアルごとにテクスチャセットを作ったドキュメント（256 × 256、ベースは白）
Document makeDocument(const Model& model)
{
    ppa3d::core::NewDocumentPlan plan{.resolution = ppa3d::core::TextureResolution::Size256,
                                      .textureSets = {}};
    for (std::size_t i = 0; i < model.materials.size(); ++i) {
        plan.textureSets.push_back(
            ppa3d::core::TextureSetPlan{.materialIndex = static_cast<std::uint32_t>(i),
                                        .name = model.materials.at(i).name,
                                        .initialBaseColor = glm::vec4(1.0F)});
    }
    return Document::create(plan, "Layer 1");
}

/// app がストロークの前に行うのと同じく、どのテクスチャセットも塗る対象のレイヤーのベースカラーを確保する
void allocateBaseColor(Document& document)
{
    for (ppa3d::core::TextureSet& texture_set : document.textureSets()) {
        document.findLayer(texture_set.activeLayer)->allocate(Channel::BaseColor);
    }
}

/// 1 フレームでストロークを始めて終える
StrokeFrame singleFrameStroke(std::vector<BrushStamp> stamps, float opacity, float hardness)
{
    return StrokeFrame{.begins = true,
                       .ends = true,
                       .stamps = std::move(stamps),
                       .color = kRed,
                       .opacity = opacity,
                       .hardness = hardness};
}

/// ワールド座標の point が、camera で描いたときに写る画素（左上が原点）
glm::vec2 project(const Camera& camera, const glm::vec3& point)
{
    const float aspect = static_cast<float>(kOffscreen.width)
                         / static_cast<float>(kOffscreen.height);
    const glm::vec4 clip = ppa3d::core::viewProjectionMatrix(camera, aspect)
                           * glm::vec4(point, 1.0F);
    const glm::vec2 ndc = glm::vec2(clip) / clip.w;
    return ((ndc * kHalf) + kHalf)
           * glm::vec2(static_cast<float>(kOffscreen.width), static_cast<float>(kOffscreen.height));
}

/// pixel の 赤 ÷ 緑（sRGB の 8bit のまま。緑が 0 なら大きな値）
float redToGreen(const Image& image, const glm::vec2& pixel)
{
    const auto column = static_cast<std::size_t>(pixel.x);
    const auto row = static_cast<std::size_t>(pixel.y);
    const std::size_t offset = ((row * image.width) + column) * kBytesPerTexel;
    const auto red = static_cast<float>(image.rgba.at(offset));
    const auto green = static_cast<float>(image.rgba.at(offset + 1));
    return red / std::max(green, 1.0F);
}

/// point を正面から distance だけ離れて見るカメラ
Camera cameraInFrontOf(const glm::vec3& point, float distance)
{
    Camera camera;
    camera.position = point + glm::vec3(0.0F, 0.0F, distance);
    camera.target = point;
    return camera;
}

/// center の左右 half_width 画素の、赤 ÷ 緑 の最小と最大
struct RatioRange
{
    float min = 0.0F;
    float max = 0.0F;
};

RatioRange ratioAround(const Image& image, const glm::vec2& center, int half_width)
{
    const float first = redToGreen(image, center);
    RatioRange range{.min = first, .max = first};
    for (int offset = -half_width; offset <= half_width; ++offset) {
        const float ratio = redToGreen(image, center + glm::vec2(static_cast<float>(offset), 0.0F));
        range.min = std::min(range.min, ratio);
        range.max = std::max(range.max, ratio);
    }
    return range;
}

/// 斜めから見るカメラ（OffscreenMeshTest の基準画像と同じ向き）
Camera obliqueCamera()
{
    Camera camera;
    constexpr glm::vec3 kPosition{2.0F, 1.5F, 2.5F};
    camera.position = kPosition;
    camera.target = glm::vec3(0.0F);
    return camera;
}

/// GPU と、model を描く MeshRenderer（ドキュメント付き）。Validation のメッセージを集める
class StrokeScene
{
public:
    explicit StrokeScene(const Model& model)
        : m_session(std::make_unique<LogSession>(m_capture.config()))
        , m_instance(Instance::create(ppa3d::test::testInstanceDesc(true)))
        , m_device(Device::create(*m_instance, DeviceDesc{}))
        , m_mesh(MeshRenderer::create(*m_device, PPA3D_SHADER_DIR, model))
        , m_offscreen(std::make_unique<OffscreenRenderer>(*m_device, kOffscreen))
        , m_document(makeDocument(model))
    {}

    /// ドキュメントを描画に結び付ける
    [[nodiscard]] bool bindDocument() { return m_mesh->setDocument(&m_document); }

    [[nodiscard]] Document& document() noexcept { return m_document; }
    [[nodiscard]] std::string gpuName() const { return m_device->gpu().name; }

    [[nodiscard]] Image render(const Camera& camera,
                               const std::optional<StrokeFrame>& stroke = std::nullopt)
    {
        return m_offscreen->render(*m_mesh,
                                   kReferenceClearColor,
                                   camera,
                                   std::nullopt,
                                   stroke,
                                   Channel::BaseColor);
    }

    /// 書き出しと同じく、テクスチャセットの合成のテクスチャを読む（読めるまで繰り返し調べる）
    [[nodiscard]] CompositeRead readComposite(std::size_t texture_set)
    {
        CompositeRead read = m_mesh->paintTextures().pollComposite(texture_set);
        while (read.status == ReadbackStatus::Pending) {
            std::this_thread::yield();
            read = m_mesh->paintTextures().pollComposite(texture_set);
        }
        return read;
    }
    /// プロジェクトの保存と同じく、レイヤーのテクスチャを読む（読めるまで繰り返し調べる）
    [[nodiscard]] ppa3d::render::LayerRead readLayer(ppa3d::core::LayerId layer,
                                                     ppa3d::core::Channel channel)
    {
        ppa3d::render::LayerRead read = m_mesh->paintTextures().pollLayer(layer, channel);
        while (read.status == ReadbackStatus::Pending) {
            std::this_thread::yield();
            read = m_mesh->paintTextures().pollLayer(layer, channel);
        }
        return read;
    }
    /// テクスチャセットの channel の合成のテクスチャを読む（読めるまで繰り返し調べる。#105）
    [[nodiscard]] ppa3d::render::LayerRead readChannelComposite(std::size_t texture_set,
                                                                ppa3d::core::Channel channel)
    {
        ppa3d::render::LayerRead read = m_mesh->paintTextures().pollChannelComposite(texture_set,
                                                                                     channel);
        while (read.status == ReadbackStatus::Pending) {
            std::this_thread::yield();
            read = m_mesh->paintTextures().pollChannelComposite(texture_set, channel);
        }
        return read;
    }
    [[nodiscard]] ppa3d::render::PaintTextures& paintTextures() { return m_mesh->paintTextures(); }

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
    Document m_document;
};

/// frames（1 回のストローク）を、テクスチャセットを 1 つずつ塗る対象にして繰り返し塗る。
/// ストロークは塗る対象のテクスチャセットにしか塗らない（#94、ADR-065）ので、面ごとにマテリアルが違う
/// モデルの全体に塗るときに使う。テクスチャセットごとにテクスチャは別なので、結果は順に依らない
void paintEveryTextureSet(StrokeScene& scene,
                          const Camera& camera,
                          const std::vector<StrokeFrame>& frames)
{
    for (std::size_t i = 0; i < scene.document().textureSets().size(); ++i) {
        ASSERT_TRUE(scene.document().setActiveTextureSet(i));
        for (const StrokeFrame& frame : frames) {
            static_cast<void>(scene.render(camera, frame));
        }
    }
}

/// 立方体の上をジグザグに動く、小さなブラシの count 個のスタンプ（一部は立方体の外）
std::vector<BrushStamp> zigzagStamps(std::size_t count)
{
    constexpr float kRadius = 4.0F;
    constexpr std::size_t kPerRow = 150;
    constexpr float kRowStep = 18.0F;
    constexpr glm::vec2 kStart{50.0F, 60.0F};
    std::vector<BrushStamp> stamps;
    stamps.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t row = i / kPerRow;
        const std::size_t step = i % kPerRow;
        const std::size_t column = row % 2 == 0 ? step : kPerRow - 1 - step;
        stamps.push_back(BrushStamp{.center = kStart
                                              + glm::vec2(static_cast<float>(column),
                                                          static_cast<float>(row) * kRowStep),
                                    .radius = kRadius});
    }
    return stamps;
}

/// stamps を per_frame 個ずつのフレームに分けた 1 回のストロークで立方体に塗り、
/// すべてのテクスチャセットの合成のテクスチャを続けて並べて返す（失敗したら空）。
/// 色はリニア 0.5 の灰色（暗い色ほど sRGB の 1 段が細かく、マスクの 1 段の丸めが大きな差に見えるため）
std::vector<std::uint8_t> paintCube(const std::vector<BrushStamp>& stamps, std::size_t per_frame)
{
    StrokeScene scene(ppa3d::core::makeCubeModel());
    if (!scene.bindDocument()) {
        return {};
    }
    allocateBaseColor(scene.document());
    const Camera camera = obliqueCamera();
    const std::span<const BrushStamp> all(stamps);
    std::vector<StrokeFrame> frames;
    for (std::size_t first = 0; first < all.size(); first += per_frame) {
        const auto part = all.subspan(first, std::min(per_frame, all.size() - first));
        StrokeFrame frame = singleFrameStroke(std::vector<BrushStamp>(part.begin(), part.end()),
                                              1.0F,
                                              kHalf);
        frame.color = glm::vec3(kHalf);
        frame.begins = first == 0;
        frame.ends = first + part.size() == all.size();
        frames.push_back(std::move(frame));
    }
    paintEveryTextureSet(scene, camera, frames);
    std::vector<std::uint8_t> pixels;
    for (std::size_t i = 0; i < scene.document().textureSets().size(); ++i) {
        const CompositeRead read = scene.readComposite(i);
        if (read.status != ReadbackStatus::Ready) {
            return {};
        }
        pixels.insert(pixels.end(), read.image.pixels.begin(), read.image.pixels.end());
    }
    EXPECT_TRUE(scene.finish());
    return pixels;
}

/// 2 つの画像の違い
struct PixelDifference
{
    int largest = 0;
    /// 白（塗っていない）でない成分の数
    std::size_t painted = 0;
};

PixelDifference comparePixels(const std::vector<std::uint8_t>& lhs,
                              const std::vector<std::uint8_t>& rhs)
{
    constexpr std::uint8_t kWhite = 255;
    PixelDifference result;
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        result.largest = std::max(result.largest, std::abs(int{lhs.at(i)} - int{rhs.at(i)}));
        result.painted += lhs.at(i) != kWhite ? 1U : 0U;
    }
    return result;
}

/// まとめ方で変わってもよい差（sRGB の 8bit の段）。切り落とす範囲が違うと、補間した位置がわずかにずれる
/// （RTX 3060 で最大 2 段）。塗り残しがあれば 60 段ほど違う
constexpr int kBatchTolerance = 3;

/// 塗った面を斜めに見る基準画像の許容誤差。異方性フィルタの計算は GPU によって違う（UHD Graphics 730 と
/// RTX 3060 の差は最大 5 段。ADR-052）。塗り残しなどの違いは、これよりずっと大きい
constexpr ppa3d::test::ImageTolerance
    kAnisotropicReferenceTolerance{.channel = 8,
                                   .mismatchRatio = ppa3d::test::kReferenceTolerance.mismatchRatio};

/// x = 0 でつながる 2 枚の正方形（makeSeamQuads）に、x = 0 を浅い角度でまたぐ細い線を塗り、縮めて見た画像
/// （UV の幅が 0.25 なら、1 画素が横に約 3 テクセル、縦に約 6 テクセル）。
/// 継ぎ目の見え方は画素との位置関係で変わるので、約 1/4 画素ずつ横にずらした 4 つの視点で見る
std::vector<Image> viewThinLine(const glm::vec2& left_uv, const glm::vec2& right_uv)
{
    constexpr float kDistance = 15.0F;
    constexpr int kViewCount = 4;
    constexpr float kViewStep = 0.0125F;
    constexpr float kRadius = 4.0F;
    constexpr float kHardness = 0.8F;
    constexpr glm::vec2 kStep{0.1F, 0.25F};
    constexpr int kCount = 60;
    StrokeScene scene(makeSeamQuads(left_uv, right_uv));
    EXPECT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    const Camera camera = cameraInFrontOf(glm::vec3(0.0F), kDistance);
    // 線の右の縁が、継ぎ目の中央を通る
    const glm::vec2 middle = project(camera, glm::vec3(0.0F)) - glm::vec2(kRadius, 0.0F);
    std::vector<BrushStamp> stamps;
    for (int i = -kCount; i <= kCount; ++i) {
        stamps.push_back(
            BrushStamp{.center = middle + (kStep * static_cast<float>(i)), .radius = kRadius});
    }
    static_cast<void>(scene.render(camera, singleFrameStroke(std::move(stamps), 1.0F, kHardness)));
    std::vector<Image> views;
    for (int i = 0; i < kViewCount; ++i) {
        const glm::vec3 target(static_cast<float>(i) * kViewStep, 0.0F, 0.0F);
        views.push_back(scene.render(cameraInFrontOf(target, kDistance)));
    }
    EXPECT_GT(redToGreen(views.front(), middle), kPaintedRatio) << "the line is not painted";
    EXPECT_TRUE(scene.finish());
    return views;
}

/// 緑の成分の差の合計（白に赤を塗ると、塗った濃さの差は緑に出る）
int totalGreenDifference(const Image& lhs, const Image& rhs)
{
    int total = 0;
    for (std::size_t i = 1; i < lhs.rgba.size(); i += kBytesPerTexel) {
        total += std::abs(int{lhs.rgba.at(i)} - int{rhs.rgba.at(i)});
    }
    return total;
}

/// すべてのテクスチャセットの合成のテクスチャを続けて並べる（読めなければ空）
std::vector<std::uint8_t> readAllComposites(StrokeScene& scene)
{
    std::vector<std::uint8_t> pixels;
    for (std::size_t i = 0; i < scene.document().textureSets().size(); ++i) {
        const CompositeRead read = scene.readComposite(i);
        if (read.status != ReadbackStatus::Ready) {
            return {};
        }
        pixels.insert(pixels.end(), read.image.pixels.begin(), read.image.pixels.end());
    }
    return pixels;
}

/// stamps を 2 フレームに分けた 1 回のストロークで塗る
void paintTwoFrames(StrokeScene& scene, const Camera& camera, const std::vector<BrushStamp>& stamps)
{
    const auto half = static_cast<std::ptrdiff_t>(stamps.size() / 2);
    StrokeFrame first = singleFrameStroke(std::vector<BrushStamp>(stamps.begin(),
                                                                  stamps.begin() + half),
                                          1.0F,
                                          kHalf);
    first.ends = false;
    static_cast<void>(scene.render(camera, first));
    StrokeFrame second = singleFrameStroke(std::vector<BrushStamp>(stamps.begin() + half,
                                                                   stamps.end()),
                                           1.0F,
                                           kHalf);
    second.begins = false;
    static_cast<void>(scene.render(camera, second));
}
} // namespace

TEST(PaintStrokeTest, StrokeAcrossTheCubeMatchesReferenceImage)
{
    // 立方体の辺をまたぐストローク（上と前の面 = 2 つのテクスチャセット）を、斜めから柔らかいブラシで塗る。
    // 塗り終えた後のフレームで、塗った結果がレイヤーに残っていることを基準画像と比べる
    const Model cube = ppa3d::core::makeCubeModel();
    StrokeScene scene(cube);
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    const Camera camera = obliqueCamera();

    // 上の面から、辺を越えて前の面へ（立方体は一辺 1）
    const glm::vec2 from = project(camera, glm::vec3(-0.2F, 0.5F, -0.3F));
    const glm::vec2 last = project(camera, glm::vec3(0.3F, -0.3F, 0.5F));
    constexpr float kRadius = 14.0F;
    constexpr float kHardness = 0.5F;
    // 半径の 1/4 ごとに当てる
    constexpr float kSpacing = kRadius / 4.0F;
    const auto count = static_cast<int>(glm::distance(from, last) / kSpacing);
    const glm::vec2 step = glm::normalize(last - from) * kSpacing;
    std::vector<BrushStamp> stamps;
    stamps.reserve(static_cast<std::size_t>(count) + 1);
    for (int i = 0; i <= count; ++i) {
        stamps.push_back(
            BrushStamp{.center = from + (step * static_cast<float>(i)), .radius = kRadius});
    }
    paintEveryTextureSet(scene, camera, {singleFrameStroke(std::move(stamps), 1.0F, kHardness)});
    const Image actual = scene.render(camera);
    const std::string gpu_name = scene.gpuName();
    EXPECT_TRUE(scene.finish());

    if (updateReferenceImagesRequested()) {
        const std::filesystem::path reference = referenceImagePath("paint-cube-stroke");
        ASSERT_TRUE(savePng(reference, actual)) << "cannot write " << reference.string();
        GTEST_SKIP() << "Updated the reference image with " << gpu_name << ": "
                     << reference.string();
    }
    EXPECT_TRUE(
        matchesReference("paint-cube-stroke", actual, gpu_name, kAnisotropicReferenceTolerance));
}

TEST(PaintStrokeTest, BatchedStampsMatchStampsPaintedOneByOne)
{
    // 1 フレームにまとめて塗っても（#189、ADR-050）、1 個ずつ塗ったときと同じ結果になる
    constexpr std::size_t kCount = 200;
    const std::vector<BrushStamp> stamps = zigzagStamps(kCount);
    const std::vector<std::uint8_t> single = paintCube(stamps, 1);
    const std::vector<std::uint8_t> batched = paintCube(stamps, kCount);
    ASSERT_FALSE(single.empty());
    ASSERT_EQ(single.size(), batched.size());
    const PixelDifference difference = comparePixels(single, batched);
    EXPECT_GT(difference.painted, 0U);
    EXPECT_LE(difference.largest, kBatchTolerance);
}

TEST(PaintStrokeTest, ManyStampsInOneFrameAreAllPainted)
{
    // フレームが遅れて、1 つのバッファ（1024 個）に入らない数のスタンプがたまっても、残らず塗る
    constexpr std::size_t kCount = 1200;
    constexpr std::size_t kPerFrame = 100;
    const std::vector<BrushStamp> stamps = zigzagStamps(kCount);
    const std::vector<std::uint8_t> split = paintCube(stamps, kPerFrame);
    const std::vector<std::uint8_t> batched = paintCube(stamps, kCount);
    ASSERT_FALSE(split.empty());
    ASSERT_EQ(split.size(), batched.size());
    const PixelDifference difference = comparePixels(split, batched);
    EXPECT_GT(difference.painted, 0U);
    EXPECT_LE(difference.largest, kBatchTolerance);
}

TEST(PaintStrokeTest, PaintsOnlyInsideTheBrush)
{
    // 正面から、中央に硬いブラシを 1 回当てる。円の中だけ赤くなり、外は白のまま
    StrokeScene scene(makeQuad());
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    const Camera camera;
    const glm::vec2 center = project(camera, glm::vec3(0.0F));
    constexpr float kRadius = 20.0F;
    const Image painting = scene.render(camera,
                                        singleFrameStroke({BrushStamp{.center = center,
                                                                      .radius = kRadius}},
                                                          1.0F,
                                                          1.0F));
    EXPECT_GT(redToGreen(painting, center), kPaintedRatio);

    // 塗り終えたら、レイヤーに書き込まれて残る
    const Image painted = scene.render(camera);
    EXPECT_GT(redToGreen(painted, center), kPaintedRatio);
    EXPECT_GT(redToGreen(painted, center + glm::vec2(kRadius - 3.0F, 0.0F)), kPaintedRatio);
    EXPECT_LT(redToGreen(painted, center + glm::vec2(kRadius + 3.0F, 0.0F)), kUnpaintedRatio);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintStrokeTest, OpacityIsLimitedWithinAStroke)
{
    // 不透明度 0.5 のスタンプを、同じ所に 3 フレームにわたって重ねても 0.5 のまま（ストローク単位。ADR-044）。
    // 次のストロークでは、その上にもう一度 0.5 で重なる
    StrokeScene scene(makeQuad());
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    const Camera camera;
    const glm::vec2 center = project(camera, glm::vec3(0.0F));
    const BrushStamp stamp{.center = center, .radius = 30.0F};

    StrokeFrame frame = singleFrameStroke({stamp, stamp}, kHalf, 1.0F);
    frame.ends = false;
    static_cast<void>(scene.render(camera, frame));
    frame.begins = false;
    static_cast<void>(scene.render(camera, frame));
    frame.ends = true;
    static_cast<void>(scene.render(camera, frame));
    const Image once = scene.render(camera);

    static_cast<void>(scene.render(camera, singleFrameStroke({stamp}, kHalf, 1.0F)));
    const Image twice = scene.render(camera);

    // 白に不透明度 0.5 の赤：リニアで (1, 0.5, 0.5)、2 回で (1, 0.25, 0.25)。
    // 緑の明るさ（sRGB）の比で確かめる：1 回目 ≒ 0.5 の明るさ、2 回目はさらに暗い
    const float once_ratio = redToGreen(once, center);
    const float twice_ratio = redToGreen(twice, center);
    // リニア 0.5 は sRGB で約 0.735、0.25 は約 0.537 なので、赤 ÷ 緑 はおよそ 1.36 と 1.86
    constexpr float kOnceRatio = 1.36F;
    constexpr float kTwiceRatio = 1.86F;
    constexpr float kRatioTolerance = 0.08F;
    EXPECT_NEAR(once_ratio, kOnceRatio, kRatioTolerance);
    EXPECT_NEAR(twice_ratio, kTwiceRatio, kRatioTolerance);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintStrokeTest, BackFacesAreNotPainted)
{
    // 裏側（−Z）から大きなスタンプで塗っても、表（+Z）は白のまま
    StrokeScene scene(makeQuad());
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    Camera behind;
    behind.position = glm::vec3(0.0F, 0.0F, -ppa3d::core::kDefaultCameraDistance);
    const glm::vec2 center = project(behind, glm::vec3(0.0F));
    static_cast<void>(
        scene.render(behind,
                     singleFrameStroke({BrushStamp{.center = center, .radius = kHugeRadius}},
                                       1.0F,
                                       1.0F)));

    const Camera front;
    const Image image = scene.render(front);
    EXPECT_LT(redToGreen(image, project(front, glm::vec3(0.0F))), kUnpaintedRatio);
    EXPECT_LT(redToGreen(image, project(front, glm::vec3(-0.8F, 0.8F, 0.0F))), kUnpaintedRatio);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintStrokeTest, HiddenSurfacesAreNotPainted)
{
    // 正面から大きなスタンプで塗る。手前の小さな正方形と、後ろの正方形の見えている所は赤くなるが、
    // 後ろの正方形の手前の正方形に隠れていた所は白のまま。それを斜めから見て確かめる
    StrokeScene scene(makeOccludedQuad());
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    const Camera front;
    paintEveryTextureSet(scene,
                         front,
                         {singleFrameStroke({BrushStamp{.center = project(front, glm::vec3(0.0F)),
                                                        .radius = kHugeRadius}},
                                            1.0F,
                                            1.0F)});

    // 右手前から見ると、隠れていた所（x = −0.25）が手前の正方形の左に見える
    Camera side;
    constexpr glm::vec3 kSidePosition{2.5F, 0.0F, 1.5F};
    side.position = kSidePosition;
    const Image image = scene.render(side);
    EXPECT_GT(redToGreen(image, project(side, kOccluderCenter)), kPaintedRatio)
        << "the front quad is not painted";
    EXPECT_GT(redToGreen(image, project(side, glm::vec3(-0.9F, 0.6F, 0.0F))), kPaintedRatio)
        << "the visible part of the back quad is not painted";
    EXPECT_LT(redToGreen(image, project(side, glm::vec3(-0.25F, 0.0F, 0.0F))), kUnpaintedRatio)
        << "the hidden part of the back quad is painted";
    EXPECT_TRUE(scene.finish());
}

TEST(PaintStrokeTest, StrokeAcrossAUvSeamMatchesReferenceImage)
{
    // 継ぎ目をまたぐストロークを塗り、継ぎ目に寄って見る（1 テクセルが約 7 画素。継ぎ目対策が無いと白い筋が見える）
    StrokeScene scene(makeSeamQuads(kLeftIsland, kRightIsland));
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    const Camera camera = cameraInFrontOf(glm::vec3(0.0F), kHalf);
    constexpr float kRadius = 60.0F;
    constexpr glm::vec2 kStep{15.0F, 5.0F};
    constexpr int kCount = 5;
    const glm::vec2 center = project(camera, glm::vec3(0.0F));
    std::vector<BrushStamp> stamps;
    for (int i = -kCount; i <= kCount; ++i) {
        stamps.push_back(
            BrushStamp{.center = center + (kStep * static_cast<float>(i)), .radius = kRadius});
    }
    static_cast<void>(scene.render(camera, singleFrameStroke(std::move(stamps), 1.0F, kHalf)));
    const Image actual = scene.render(camera);
    const std::string gpu_name = scene.gpuName();
    EXPECT_TRUE(scene.finish());

    if (updateReferenceImagesRequested()) {
        const std::filesystem::path reference = referenceImagePath("paint-uv-seam");
        ASSERT_TRUE(savePng(reference, actual)) << "cannot write " << reference.string();
        GTEST_SKIP() << "Updated the reference image with " << gpu_name << ": "
                     << reference.string();
    }
    EXPECT_TRUE(matchesReference("paint-uv-seam", actual, gpu_name));
}

TEST(PaintStrokeTest, UvSeamsHaveNoGap)
{
    // 継ぎ目の両側を全部塗る。塗っている最中も塗り終わった後も、寄っても引いても（ミップマップを読む）白い筋が出ない
    StrokeScene scene(makeSeamQuads(kLeftIsland, kRightIsland));
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    constexpr int kHalfWidth = 10;
    const Camera near = cameraInFrontOf(glm::vec3(0.0F), kHalf);
    const Camera normal;
    StrokeFrame stroke = singleFrameStroke({BrushStamp{.center = project(normal, glm::vec3(0.0F)),
                                                       .radius = kHugeRadius}},
                                           1.0F,
                                           1.0F);
    stroke.ends = false;
    const Image painting = scene.render(normal, stroke);
    EXPECT_GT(ratioAround(painting, project(normal, glm::vec3(0.0F)), kHalfWidth).min,
              kPaintedRatio);
    stroke.begins = false;
    stroke.ends = true;
    static_cast<void>(scene.render(normal, stroke));

    const Image near_image = scene.render(near);
    EXPECT_GT(ratioAround(near_image, project(near, glm::vec3(0.0F)), kHalfWidth).min,
              kPaintedRatio);
    // 2 枚で約 30 画素の幅になるまで離れる（1 画素が約 5 テクセル）
    constexpr float kFarDistance = 20.0F;
    constexpr int kFarHalfWidth = 4;
    const Camera far = cameraInFrontOf(glm::vec3(0.0F), kFarDistance);
    const Image far_image = scene.render(far);
    EXPECT_GT(ratioAround(far_image, project(far, glm::vec3(0.0F)), kFarHalfWidth).min,
              kPaintedRatio);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintStrokeTest, UvSeamsDoNotCutTheEdgeOfAThinStroke)
{
    // 同じ線を、UV がつながった 2 枚（x = 0 が継ぎ目にならない）と、継ぎ目のある 2 枚に塗って比べる（#192）。
    // 粗いミップマップを読むと、継ぎ目の両側が片側だけの平均になり、線の縁が段になって切れる
    const std::vector<Image> connected = viewThinLine(glm::vec2(0.25F, 0.5F),
                                                      glm::vec2(0.5F, 0.75F));
    const std::vector<Image> seam = viewThinLine(glm::vec2(0.75F, 1.0F), glm::vec2(0.0F, 0.25F));
    int total = 0;
    for (std::size_t view = 0; view < seam.size(); ++view) {
        total += totalGreenDifference(connected.at(view), seam.at(view));
    }
    // UHD Graphics 730 で 197、RTX 3060 で 246。異方性フィルタと段の指定のどちらかが欠けると 800〜1000、
    // 両方ないと約 3400 になる
    constexpr int kTolerance = 500;
    EXPECT_LT(total, kTolerance) << "the edge of the stroke is cut at the UV seam";
}

TEST(PaintStrokeTest, PaddingDoesNotSpreadIntoTheNextIsland)
{
    // UV アイランドの隙間が 4 テクセルしかない（広げる距離の 16 より狭い）とき、左だけを塗っても右は白のまま
    constexpr float kTexels = 256.0F;
    constexpr glm::vec2 kLeft{64.0F / kTexels, 124.0F / kTexels};
    constexpr glm::vec2 kRight{128.0F / kTexels, 188.0F / kTexels};
    StrokeScene scene(makeSeamQuads(kLeft, kRight));
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    const Camera camera = cameraInFrontOf(glm::vec3(0.0F), kHalf);
    const glm::vec2 seam = project(camera, glm::vec3(0.0F));
    // 円の右端が継ぎ目に触れる大きな円（継ぎ目の近くではほぼ縦の線）
    constexpr float kRadius = 5000.0F;
    static_cast<void>(
        scene.render(camera,
                     singleFrameStroke({BrushStamp{.center = seam - glm::vec2(kRadius, 0.0F),
                                                   .radius = kRadius}},
                                       1.0F,
                                       1.0F)));
    const Image image = scene.render(camera);
    constexpr int kHalfWidth = 8;
    const glm::vec2 side(static_cast<float>(kHalfWidth) + 2.0F, 0.0F);
    EXPECT_GT(ratioAround(image, seam - (side * 3.0F), kHalfWidth).min, kPaintedRatio);
    EXPECT_LT(ratioAround(image, seam + side, kHalfWidth).max, kUnpaintedRatio);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintStrokeTest, TextureEdgesDoNotShowTheOppositeSide)
{
    // UV を 0〜1 の端まで使う正方形の右半分だけを塗る。左端に寄って見ても、反対側（右端）の赤が混ざらない
    StrokeScene scene(makeQuad());
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    const Camera normal;
    const glm::vec2 center = project(normal, glm::vec3(0.0F));
    static_cast<void>(
        scene.render(normal,
                     singleFrameStroke({BrushStamp{.center = center + glm::vec2(kHugeRadius, 0.0F),
                                                   .radius = kHugeRadius}},
                                       1.0F,
                                       1.0F)));
    // 端から 1/16 テクセルほど内側を、1 テクセルが約 24 画素になるまで寄って見る
    constexpr float kEdgeInset = 0.0005F;
    constexpr float kEdgeDistance = 0.1F;
    const glm::vec3 left_edge(-1.0F + kEdgeInset, 0.0F, 0.0F);
    const glm::vec3 right_edge(1.0F - kEdgeInset, 0.0F, 0.0F);
    const Camera left = cameraInFrontOf(left_edge, kEdgeDistance);
    const Camera right = cameraInFrontOf(right_edge, kEdgeDistance);
    EXPECT_LT(redToGreen(scene.render(left), project(left, left_edge)), kUnpaintedRatio);
    EXPECT_GT(redToGreen(scene.render(right), project(right, right_edge)), kPaintedRatio);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintStrokeTest, ExportedTextureIsSrgbAndIncludesThePadding)
{
    // 書き出し（#86）：継ぎ目の両側をリニア 0.5 の赤で塗り、合成のテクスチャを読む
    StrokeScene scene(makeSeamQuads(kLeftIsland, kRightIsland));
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    const Camera camera;
    StrokeFrame stroke = singleFrameStroke({BrushStamp{.center = project(camera, glm::vec3(0.0F)),
                                                       .radius = kHugeRadius}},
                                           1.0F,
                                           1.0F);
    stroke.color = glm::vec3(kHalf, 0.0F, 0.0F);
    static_cast<void>(scene.render(camera, stroke));

    const CompositeRead read = scene.readComposite(0);
    ASSERT_EQ(read.status, ReadbackStatus::Ready);
    constexpr std::uint32_t kSize = 256;
    ASSERT_EQ(read.image.width, kSize);
    ASSERT_EQ(read.image.height, kSize);
    ASSERT_EQ(read.image.pixels.size(), std::size_t{kSize} * kSize * kBytesPerTexel);
    const auto texel = [&read](std::size_t column) {
        constexpr std::size_t kRow = 128; // アイランドの縦の範囲（64〜192）の中央
        const std::size_t offset = ((kRow * kSize) + column) * kBytesPerTexel;
        const std::span<const std::uint8_t> bytes = std::span(read.image.pixels)
                                                        .subspan(offset, kBytesPerTexel);
        return std::vector<int>(bytes.begin(), bytes.end());
    };
    // 左のアイランドは 26〜102 列。リニアの 0.5 は sRGB の 188（リニアのままなら 128）
    constexpr std::size_t kInside = 64;
    constexpr std::size_t kPadded = 108;
    constexpr std::size_t kFarOutside = 128;
    constexpr int kSrgbHalf = 188;
    constexpr int kWhite = 255;
    const std::vector<int> inside = texel(kInside);
    EXPECT_NEAR(inside.at(0), kSrgbHalf, 1);
    EXPECT_EQ(inside.at(1), 0);
    EXPECT_EQ(inside.at(2), 0);
    EXPECT_EQ(inside.at(3), kWhite);
    EXPECT_EQ(texel(kPadded), inside);                                                 // 埋めた外側
    EXPECT_EQ(texel(kFarOutside), (std::vector<int>{kWhite, kWhite, kWhite, kWhite})); // ベースの白
    EXPECT_TRUE(scene.finish());
}

TEST(PaintStrokeTest, ReadingTheCompositeWaitsForTheNextFrame)
{
    StrokeScene scene(makeOccludedQuad());
    ASSERT_TRUE(scene.bindDocument());
    // まだ合成していない間は始めない
    EXPECT_EQ(scene.paintTextures().pollComposite(0).status, ReadbackStatus::Pending);
    EXPECT_EQ(scene.paintTextures().pollComposite(0).status, ReadbackStatus::Pending);
    static_cast<void>(scene.render(Camera{}));
    EXPECT_EQ(scene.readComposite(0).status, ReadbackStatus::Ready);
    // 途中で別のテクスチャセットを読む・やめる・ドキュメントを外しても、問題なく片付く
    static_cast<void>(scene.paintTextures().pollComposite(0));
    EXPECT_EQ(scene.readComposite(1).status, ReadbackStatus::Ready);
    static_cast<void>(scene.paintTextures().pollComposite(0));
    scene.paintTextures().cancelCompositeRead();
    static_cast<void>(scene.paintTextures().pollComposite(0));
    ASSERT_TRUE(scene.bindDocument());
    // 無いテクスチャセットは読めない
    EXPECT_EQ(scene.paintTextures().pollComposite(2).status, ReadbackStatus::Failed);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintStrokeTest, SavingReadsTheLayerTextureAsItIs)
{
    // プロジェクトの保存（#96、ADR-057）：塗ったレイヤーのテクスチャを、形式のまま読む
    StrokeScene scene(makeSeamQuads(kLeftIsland, kRightIsland));
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    const ppa3d::core::LayerId layer = scene.document().textureSets().at(0).activeLayer;
    // 合成し直す印が付いている間（塗り終わったストロークを写していないかもしれない）は始めない
    EXPECT_EQ(scene.paintTextures().pollLayer(layer, Channel::BaseColor).status,
              ReadbackStatus::Pending);
    const Camera camera;
    StrokeFrame stroke = singleFrameStroke({BrushStamp{.center = project(camera, glm::vec3(0.0F)),
                                                       .radius = kHugeRadius}},
                                           1.0F,
                                           1.0F);
    stroke.color = glm::vec3(kHalf, 0.0F, 0.0F);
    static_cast<void>(scene.render(camera, stroke));

    const ppa3d::render::LayerRead read = scene.readLayer(layer, Channel::BaseColor);
    ASSERT_EQ(read.status, ReadbackStatus::Ready);
    constexpr std::uint32_t kSize = 256;
    EXPECT_EQ(read.image.format, ppa3d::core::ChannelFormat::Rgba8Srgb);
    ASSERT_EQ(read.image.width, kSize);
    ASSERT_EQ(read.image.height, kSize);
    ASSERT_EQ(read.image.pixels.size(), std::size_t{kSize} * kSize * kBytesPerTexel);
    const auto texel = [&read](std::size_t column) {
        constexpr std::size_t kRow = 128; // アイランドの縦の範囲（64〜192）の中央
        const std::size_t offset = ((kRow * kSize) + column) * kBytesPerTexel;
        const std::span<const std::uint8_t> bytes = std::span(read.image.pixels)
                                                        .subspan(offset, kBytesPerTexel);
        return std::vector<int>(bytes.begin(), bytes.end());
    };
    // 左のアイランドの中はリニア 0.5 の赤（sRGB の 188）で覆われる。レイヤーには継ぎ目の外側を埋めない
    constexpr std::size_t kInside = 64;
    constexpr std::size_t kFarOutside = 128;
    constexpr int kSrgbHalf = 188;
    constexpr int kOpaque = 255;
    const std::vector<int> inside = texel(kInside);
    EXPECT_NEAR(inside.at(0), kSrgbHalf, 1);
    EXPECT_EQ(inside.at(1), 0);
    EXPECT_EQ(inside.at(2), 0);
    EXPECT_EQ(inside.at(3), kOpaque);
    EXPECT_EQ(texel(kFarOutside).at(3), 0); // 塗っていない所は透明

    // 確保していないチャンネル・無いレイヤーは読めない。途中でやめても片付く
    EXPECT_EQ(scene.paintTextures().pollLayer(layer, Channel::Roughness).status,
              ReadbackStatus::Failed);
    EXPECT_EQ(scene.paintTextures().pollLayer(ppa3d::core::LayerId{99}, Channel::BaseColor).status,
              ReadbackStatus::Failed);
    static_cast<void>(scene.paintTextures().pollLayer(layer, Channel::BaseColor));
    scene.paintTextures().cancelLayerRead();
    static_cast<void>(scene.paintTextures().pollLayer(layer, Channel::BaseColor));
    EXPECT_TRUE(scene.finish()); // 読んでいる途中で壊しても、Validation Layer の問題は出ない
}

TEST(PaintStrokeTest, OpeningUploadsTheLayerTextureAsItIs)
{
    // プロジェクトを開く（#97、ADR-058）：保存した画素をレイヤーのテクスチャに送り、そのまま読めて合成にも出る
    StrokeScene scene(makeSeamQuads(kLeftIsland, kRightIsland));
    ASSERT_TRUE(scene.bindDocument());
    const ppa3d::core::LayerId layer = scene.document().textureSets().at(0).activeLayer;
    scene.document().findLayer(layer)->allocate(Channel::BaseColor);
    scene.document().findLayer(layer)->allocate(Channel::Roughness);
    scene.document().findLayer(layer)->allocate(Channel::Height);
    const std::uint32_t size = scene.paintTextures().documentTextureSize();
    const auto make_image = [size](Channel channel, std::uint8_t red) {
        ppa3d::core::TextureImage image{.format = ppa3d::core::channelFormat(channel),
                                        .width = size,
                                        .height = size,
                                        .pixels = {}};
        const std::uint32_t texel = ppa3d::core::bytesPerTexel(image.format);
        image.pixels.resize(std::size_t{size} * size * texel);
        for (std::size_t i = 0; i < image.pixels.size(); i += texel) {
            image.pixels.at(i) = red;
            if (texel == kBytesPerTexel) {
                constexpr std::uint8_t kOpaqueAlpha = 255;
                image.pixels.at(i + 3) = kOpaqueAlpha;
            }
        }
        return image;
    };
    constexpr std::uint8_t kSrgbHalf = 188;
    constexpr std::uint8_t kRoughness = 77;
    const ppa3d::core::TextureImage base_color = make_image(Channel::BaseColor, kSrgbHalf);
    const ppa3d::core::TextureImage roughness = make_image(Channel::Roughness, kRoughness);
    // 高さ（RG16。ADR-069）はバイトごとに値を変え、16bit の値と不透明度がそのまま残るか確かめる
    ppa3d::core::TextureImage height = make_image(Channel::Height, 0);
    constexpr std::size_t kByteStep = 7;
    for (std::size_t i = 0; i < height.pixels.size(); ++i) {
        height.pixels.at(i) = static_cast<std::uint8_t>(i * kByteStep);
    }
    ASSERT_TRUE(scene.paintTextures().uploadLayer(layer, Channel::BaseColor, base_color));
    ASSERT_TRUE(scene.paintTextures().uploadLayer(layer, Channel::Roughness, roughness));
    ASSERT_TRUE(scene.paintTextures().uploadLayer(layer, Channel::Height, height));
    // 形式・大きさが違う画像、ドキュメントに無いレイヤーは送らない
    EXPECT_FALSE(scene.paintTextures().uploadLayer(layer, Channel::BaseColor, roughness));
    ppa3d::core::TextureImage small = base_color;
    small.width = size / 2;
    EXPECT_FALSE(scene.paintTextures().uploadLayer(layer, Channel::BaseColor, small));
    EXPECT_FALSE(
        scene.paintTextures().uploadLayer(ppa3d::core::LayerId{99}, Channel::BaseColor, base_color));

    static_cast<void>(scene.render(Camera{}));
    const ppa3d::render::LayerRead read_color = scene.readLayer(layer, Channel::BaseColor);
    ASSERT_EQ(read_color.status, ReadbackStatus::Ready);
    EXPECT_EQ(read_color.image.pixels, base_color.pixels);
    const ppa3d::render::LayerRead read_roughness = scene.readLayer(layer, Channel::Roughness);
    ASSERT_EQ(read_roughness.status, ReadbackStatus::Ready);
    EXPECT_EQ(read_roughness.image.pixels, roughness.pixels);
    const ppa3d::render::LayerRead read_height = scene.readLayer(layer, Channel::Height);
    ASSERT_EQ(read_height.status, ReadbackStatus::Ready);
    EXPECT_EQ(read_height.image.pixels, height.pixels);

    // 合成のテクスチャ（ベースカラー）にも、送った色が出る
    const CompositeRead composite = scene.readComposite(0);
    ASSERT_EQ(composite.status, ReadbackStatus::Ready);
    constexpr std::size_t kInside = (std::size_t{128} * 256) + 64; // 左のアイランドの中
    EXPECT_NEAR(composite.image.pixels.at(kInside * kBytesPerTexel), kSrgbHalf, 1);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintStrokeTest, SavedChannelsReopenWithTheSamePixels)
{
    // 保存して開き直す（#96、#97、ADR-069）：どのチャンネルも、GPU から読んだ画素をファイルに書き、
    // 読み直して GPU に送ると、値と不透明度が 1 段も変わらない。保存の読み戻しは app と同じ pollLayer
    StrokeScene scene(makeSeamQuads(kLeftIsland, kRightIsland));
    ASSERT_TRUE(scene.bindDocument());
    const ppa3d::core::LayerId layer = scene.document().textureSets().at(0).activeLayer;
    const std::uint32_t size = scene.paintTextures().documentTextureSize();
    std::vector<ppa3d::core::TextureImage> sent;
    for (const Channel channel : ppa3d::core::kChannels) {
        scene.document().findLayer(layer)->allocate(channel);
        ppa3d::core::TextureImage image{.format = ppa3d::core::channelFormat(channel),
                                        .width = size,
                                        .height = size,
                                        .pixels = {}};
        image.pixels.resize(std::size_t{size} * size * ppa3d::core::bytesPerTexel(image.format));
        // チャンネルごと・バイトごとに違う値にする
        constexpr std::size_t kByteStep = 7;
        const std::size_t offset = ppa3d::core::channelIndex(channel);
        for (std::size_t i = 0; i < image.pixels.size(); ++i) {
            image.pixels.at(i) = static_cast<std::uint8_t>((i * kByteStep) + offset);
        }
        ASSERT_TRUE(scene.paintTextures().uploadLayer(layer, channel, image));
        sent.push_back(std::move(image));
    }
    static_cast<void>(scene.render(Camera{}));

    // 保存（ProjectSaver と同じく、1 枚ずつ GPU から読んで書く）
    const std::filesystem::path folder = std::filesystem::path(PPA3D_TEST_OUTPUT_DIR) / "project";
    std::filesystem::create_directories(folder);
    const std::filesystem::path path = folder / "every-channel.3dppa";
    const std::string json = ppa3d::io::makeProjectJson(
        ppa3d::io::ProjectDescription{.document = &scene.document(),
                                      .model = {},
                                      .projectPath = path,
                                      .appVersion = "test"});
    ppa3d::io::ProjectWriter writer(path);
    ASSERT_TRUE(writer.open().ok());
    ASSERT_TRUE(writer.addEntry(ppa3d::io::kProjectJsonEntry, json).ok());
    for (const Channel channel : ppa3d::core::kChannels) {
        const ppa3d::render::LayerRead read = scene.readLayer(layer, channel);
        ASSERT_EQ(read.status, ReadbackStatus::Ready);
        ASSERT_TRUE(writer.addImage(ppa3d::io::layerImageEntry(layer, channel), read.image).ok());
    }
    ASSERT_TRUE(writer.commit().ok());

    // 開き直す（ProjectLoader と同じく、読み直した画像をレイヤーのテクスチャに送る）
    ppa3d::io::ProjectReader reader;
    ASSERT_TRUE(reader.open(path).ok());
    const std::optional<ppa3d::io::ProjectContents> contents = reader.takeContents();
    if (!contents) {
        FAIL() << "the project has no contents";
    }
    const ppa3d::core::Layer* reopened = contents.value().document.findLayer(layer);
    ASSERT_NE(reopened, nullptr);
    for (const Channel channel : ppa3d::core::kChannels) {
        SCOPED_TRACE(std::string(ppa3d::core::channelName(channel)));
        EXPECT_TRUE(reopened->isAllocated(channel));
        ppa3d::core::TextureImage image;
        ASSERT_TRUE(reader.readImage(layer, channel, image).ok());
        EXPECT_EQ(image.pixels, sent.at(ppa3d::core::channelIndex(channel)).pixels);
        ASSERT_TRUE(scene.paintTextures().uploadLayer(layer, channel, image));
    }
    reader.close();
    static_cast<void>(scene.render(Camera{}));
    for (const Channel channel : ppa3d::core::kChannels) {
        SCOPED_TRACE(std::string(ppa3d::core::channelName(channel)));
        const ppa3d::render::LayerRead read = scene.readLayer(layer, channel);
        ASSERT_EQ(read.status, ReadbackStatus::Ready);
        EXPECT_EQ(read.image.pixels, sent.at(ppa3d::core::channelIndex(channel)).pixels);
    }
    EXPECT_TRUE(scene.finish());
}

TEST(PaintStrokeTest, UndoAndRedoRestoreTheLayerExactly)
{
    // タイルの Undo（#89、ADR-053）：取り消し・やり直しで、合成の結果が 1 段も違わずに戻る
    StrokeScene scene(ppa3d::core::makeCubeModel());
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    const Camera camera = obliqueCamera();
    static_cast<void>(scene.render(camera));
    const std::vector<std::uint8_t> unpainted = readAllComposites(scene);
    ASSERT_FALSE(unpainted.empty());

    constexpr std::size_t kStamps = 600;
    paintTwoFrames(scene, camera, zigzagStamps(kStamps));
    const std::vector<std::uint8_t> first = readAllComposites(scene);
    auto first_changes = scene.paintTextures().takeStrokeChanges();
    ASSERT_EQ(first_changes.size(), 1U);
    EXPECT_GT(first_changes.front()->memoryBytes(), 0U);
    EXPECT_TRUE(scene.paintTextures().takeStrokeChanges().empty()); // 渡したものは返さない

    // 2 回目は大きなブラシで、1 回目の上にも重ねて塗る
    std::vector<BrushStamp> wide = zigzagStamps(kStamps);
    constexpr float kWider = 3.0F;
    for (BrushStamp& stamp : wide) {
        stamp.radius *= kWider;
    }
    paintTwoFrames(scene, camera, wide);
    const std::vector<std::uint8_t> second = readAllComposites(scene);
    auto second_changes = scene.paintTextures().takeStrokeChanges();
    ASSERT_EQ(second_changes.size(), 1U);
    ASSERT_GT(comparePixels(first, unpainted).painted, 0U);
    ASSERT_GT(comparePixels(first, second).largest, 0);

    const auto expect_same = [&scene, &camera](const std::vector<std::uint8_t>& expected) {
        static_cast<void>(scene.render(camera)); // 頼んだ取り消し・やり直しを行う
        const std::vector<std::uint8_t> actual = readAllComposites(scene);
        ASSERT_EQ(actual.size(), expected.size());
        EXPECT_EQ(comparePixels(expected, actual).largest, 0);
    };
    constexpr int kRepeats = 3;
    for (int i = 0; i < kRepeats; ++i) {
        second_changes.front()->undo();
        expect_same(first);
        first_changes.front()->undo();
        expect_same(unpainted);
        first_changes.front()->redo();
        expect_same(first);
        second_changes.front()->redo();
        expect_same(second);
    }
    // 1 フレームに続けて頼んでも、頼んだ順に行う
    second_changes.front()->undo();
    first_changes.front()->undo();
    first_changes.front()->redo();
    expect_same(first);

    // 履歴から捨てても、残りの取り消しはそのまま使える
    second_changes.clear();
    first_changes.front()->undo();
    expect_same(unpainted);
    EXPECT_TRUE(scene.finish());
    // 描画が先に無くなっても、何もしない
    first_changes.front()->redo();
    first_changes.clear();
}

namespace {

/// channels（チャンネルと値）だけを塗るブラシの選択（#104、ADR-070）
ppa3d::core::PaintChannels paintChannels(std::initializer_list<std::pair<Channel, float>> channels)
{
    ppa3d::core::PaintChannels selection;
    selection.enabled.fill(false);
    for (const auto& [channel, value] : channels) {
        selection.enabled.at(ppa3d::core::channelIndex(channel)) = true;
        selection.values.at(ppa3d::core::channelIndex(channel)) = value;
    }
    return selection;
}

/// レイヤーの画像の、左のアイランドの中（行 128・列 64）のテクセルのバイト
std::vector<int> islandTexel(const ppa3d::core::TextureImage& image)
{
    constexpr std::size_t kRow = 128;
    constexpr std::size_t kColumn = 64;
    const std::size_t bytes = ppa3d::core::bytesPerTexel(image.format);
    const std::size_t offset = ((kRow * image.width) + kColumn) * bytes;
    const std::span<const std::uint8_t> texel = std::span(image.pixels).subspan(offset, bytes);
    return {texel.begin(), texel.end()};
}

} // namespace

TEST(PaintStrokeTest, StrokePaintsOnlyTheSelectedChannels)
{
    // 描くチャンネルの選択（#104、F-25、ADR-070）：選んだチャンネルだけを塗り、ほかのチャンネルは 1 段も変えない。
    // 1 回のストロークで塗ったチャンネルは、まとめて 1 回で取り消し・やり直しできる
    StrokeScene scene(makeSeamQuads(kLeftIsland, kRightIsland));
    ASSERT_TRUE(scene.bindDocument());
    ppa3d::core::Layer& layer = *scene.document().findLayer(
        scene.document().textureSets().at(0).activeLayer);
    const Camera camera;
    const auto stroke_with = [&camera](const ppa3d::core::PaintChannels& channels) {
        StrokeFrame stroke = singleFrameStroke({BrushStamp{.center = project(camera,
                                                                             glm::vec3(0.0F)),
                                                           .radius = kHugeRadius}},
                                               1.0F,
                                               1.0F);
        stroke.color = glm::vec3(kHalf, 0.0F, 0.0F);
        stroke.channels = channels;
        return stroke;
    };
    const auto read = [&scene, &layer](Channel channel) {
        const ppa3d::render::LayerRead result = scene.readLayer(layer.id(), channel);
        EXPECT_EQ(result.status, ReadbackStatus::Ready) << ppa3d::core::channelName(channel);
        return result.image;
    };

    // 1 回目：ベースカラーとメタリック（app と同じく、塗る前に確保する）。値はちょうど半分の段にならないものにする
    // （0.5 × 255 = 127.5 の丸め方は GPU によって違う）
    constexpr float kMetallic = 0.4F;
    layer.allocate(Channel::BaseColor);
    layer.allocate(Channel::Metallic);
    static_cast<void>(scene.render(camera,
                                   stroke_with(paintChannels({{Channel::BaseColor, 0.0F},
                                                              {Channel::Metallic, kMetallic}}))));
    ASSERT_EQ(scene.paintTextures().takeStrokeChanges().size(), 1U);
    const ppa3d::core::TextureImage base_color = read(Channel::BaseColor);
    const ppa3d::core::TextureImage metallic = read(Channel::Metallic);
    constexpr int kSrgbHalf = 188;
    constexpr int kMetallicByte = 102; // 0.4 × 255
    constexpr int kOpaque = 255;
    // リニア 0.5 の sRGB は 187.5 なので、丸め方は GPU によって違う
    const std::vector<int> color_texel = islandTexel(base_color);
    ASSERT_EQ(color_texel.size(), 4U);
    EXPECT_NEAR(color_texel.at(0), kSrgbHalf, 1);
    EXPECT_EQ(color_texel.at(1), 0);
    EXPECT_EQ(color_texel.at(2), 0);
    EXPECT_EQ(color_texel.at(3), kOpaque);
    EXPECT_EQ(islandTexel(metallic), (std::vector<int>{kMetallicByte, kOpaque}));
    // 選んでいないチャンネルのテクスチャは作らない
    EXPECT_EQ(scene.paintTextures().pollLayer(layer.id(), Channel::Roughness).status,
              ReadbackStatus::Failed);

    // 2 回目：ラフネス（RG8）と高さ（RG16）だけ。ベースカラー・メタリックは変わらない
    layer.allocate(Channel::Roughness);
    layer.allocate(Channel::Height);
    constexpr float kRoughness = 0.25F;
    constexpr float kHeight = 0.75F;
    static_cast<void>(scene.render(camera,
                                   stroke_with(paintChannels({{Channel::Roughness, kRoughness},
                                                              {Channel::Height, kHeight}}))));
    auto changes = scene.paintTextures().takeStrokeChanges();
    ASSERT_EQ(changes.size(), 1U);
    EXPECT_EQ(read(Channel::BaseColor).pixels, base_color.pixels);
    EXPECT_EQ(read(Channel::Metallic).pixels, metallic.pixels);
    const ppa3d::core::TextureImage roughness = read(Channel::Roughness);
    const ppa3d::core::TextureImage height = read(Channel::Height);
    constexpr int kRoughnessByte = 64;  // 0.25 × 255 = 63.75
    constexpr int kHeightValue = 49151; // 0.75 × 65535 = 49151.25
    constexpr int kByte = 256;
    EXPECT_EQ(islandTexel(roughness), (std::vector<int>{kRoughnessByte, kOpaque}));
    EXPECT_EQ(islandTexel(height),
              (std::vector<int>{kHeightValue % kByte, kHeightValue / kByte, kOpaque, kOpaque}));

    // 取り消すと、ラフネスと高さが塗る前（透明）に戻り、やり直すと塗った後に戻る
    changes.front()->undo();
    static_cast<void>(scene.render(camera));
    EXPECT_EQ(islandTexel(read(Channel::Roughness)), (std::vector<int>{0, 0}));
    EXPECT_EQ(islandTexel(read(Channel::Height)), (std::vector<int>{0, 0, 0, 0}));
    EXPECT_EQ(read(Channel::BaseColor).pixels, base_color.pixels);
    changes.front()->redo();
    static_cast<void>(scene.render(camera));
    EXPECT_EQ(read(Channel::Roughness).pixels, roughness.pixels);
    EXPECT_EQ(read(Channel::Height).pixels, height.pixels);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintStrokeTest, PaintedChannelsAreShownWhilePainting)
{
    // 塗っている間は、塗っているチャンネルの合成にマスクでストロークの値を重ねて見せる（ADR-071）。
    // 塗っていないチャンネル（ベースカラー）の合成は変えない。塗り終わると、レイヤーに書いた値で同じ表示になる
    StrokeScene scene(makeSeamQuads(kLeftIsland, kRightIsland));
    ASSERT_TRUE(scene.bindDocument());
    ppa3d::core::Layer& layer = *scene.document().findLayer(
        scene.document().textureSets().at(0).activeLayer);
    layer.allocate(Channel::Roughness);
    const Camera camera;
    StrokeFrame stroke = singleFrameStroke({BrushStamp{.center = project(camera, glm::vec3(0.0F)),
                                                       .radius = kHugeRadius}},
                                           1.0F,
                                           1.0F);
    constexpr float kRoughness = 0.25F;
    constexpr int kRoughnessByte = 64; // 0.25 × 255 = 63.75
    stroke.channels = paintChannels({{Channel::Roughness, kRoughness}});
    stroke.ends = false;
    static_cast<void>(scene.render(camera));
    const ppa3d::render::LayerRead before = scene.readChannelComposite(0, Channel::BaseColor);
    ASSERT_EQ(before.status, ReadbackStatus::Ready);

    static_cast<void>(scene.render(camera, stroke));
    ASSERT_TRUE(scene.paintTextures().isStroking());
    const ppa3d::render::LayerRead painting = scene.readChannelComposite(0, Channel::Roughness);
    ASSERT_EQ(painting.status, ReadbackStatus::Ready);
    EXPECT_EQ(painting.image.width, scene.paintTextures().documentTextureSize());
    EXPECT_EQ(islandTexel(painting.image).at(0), kRoughnessByte);
    // レイヤーにはまだ書いていない（塗っている途中は、レイヤーの読み戻しを始めない）
    EXPECT_EQ(scene.paintTextures().pollLayer(layer.id(), Channel::Roughness).status,
              ReadbackStatus::Pending);
    const ppa3d::render::LayerRead base_color = scene.readChannelComposite(0, Channel::BaseColor);
    ASSERT_EQ(base_color.status, ReadbackStatus::Ready);
    EXPECT_EQ(base_color.image.pixels, before.image.pixels);

    StrokeFrame end{.begins = false, .ends = true, .stamps = {}, .color = kRed};
    end.channels = stroke.channels;
    static_cast<void>(scene.render(camera, end));
    static_cast<void>(scene.render(camera));
    ASSERT_FALSE(scene.paintTextures().isStroking());
    const ppa3d::render::LayerRead painted = scene.readChannelComposite(0, Channel::Roughness);
    ASSERT_EQ(painted.status, ReadbackStatus::Ready);
    EXPECT_EQ(painted.image.pixels, painting.image.pixels);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintStrokeTest, StrokeWithoutChannelsPaintsNothing)
{
    StrokeScene scene(makeSeamQuads(kLeftIsland, kRightIsland));
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    const Camera camera;
    StrokeFrame stroke = singleFrameStroke({BrushStamp{.center = project(camera, glm::vec3(0.0F)),
                                                       .radius = kHugeRadius}},
                                           1.0F,
                                           1.0F);
    stroke.channels = paintChannels({});
    static_cast<void>(scene.render(camera, stroke));
    EXPECT_TRUE(scene.paintTextures().takeStrokeChanges().empty());
    EXPECT_TRUE(scene.finish());
}
TEST(PaintStrokeTest, StrokeOutsideTheModelLeavesNoUndo)
{
    StrokeScene scene(ppa3d::core::makeCubeModel());
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    // 画面の隅（立方体の外）だけを塗る
    constexpr glm::vec2 kCorner{2.0F, 2.0F};
    static_cast<void>(
        scene.render(obliqueCamera(),
                     singleFrameStroke({BrushStamp{.center = kCorner, .radius = 1.0F}}, 1.0F, 1.0F)));
    EXPECT_TRUE(scene.paintTextures().takeStrokeChanges().empty());
    EXPECT_TRUE(scene.finish());
}

TEST(PaintStrokeTest, DuplicatingFollowsUndoInRequestOrder)
{
    // レイヤーの複製は、取り消しのタイルの写しと頼んだ順に行う（#210、ADR-064）。
    // 同じフレームで「取り消してから複製」なら塗る前の、「複製してから取り消し」なら塗った後の画素を写す
    StrokeScene scene(ppa3d::core::makeCubeModel());
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    const Camera camera = obliqueCamera();
    static_cast<void>(scene.render(camera));
    const ppa3d::core::LayerId layer = scene.document().textureSets().at(0).activeLayer;

    constexpr std::size_t kStamps = 600;
    paintTwoFrames(scene, camera, zigzagStamps(kStamps));
    auto changes = scene.paintTextures().takeStrokeChanges();
    ASSERT_EQ(changes.size(), 1U);
    const ppa3d::render::LayerRead painted = scene.readLayer(layer, Channel::BaseColor);
    ASSERT_EQ(painted.status, ReadbackStatus::Ready);

    ppa3d::core::CommandHistory history;
    auto& paint = scene.paintTextures();
    const auto duplicate = [&] {
        auto command = std::make_unique<ppa3d::core::DuplicateLayerCommand>(layer,
                                                                            "Copy",
                                                                            paint.layerReleaser(),
                                                                            paint.layerPixelWriter());
        const ppa3d::core::DuplicateLayerCommand* added = command.get();
        EXPECT_TRUE(history.execute(std::move(command), scene.document()));
        return added->layer();
    };
    const auto read = [&scene](ppa3d::core::LayerId layer_id) {
        return scene.readLayer(layer_id, Channel::BaseColor).image.pixels;
    };

    // 取り消してから複製（読む前に 1 フレーム描く）
    changes.front()->undo();
    const ppa3d::core::LayerId before = duplicate();
    EXPECT_TRUE(paint.hasLayerOperations());
    static_cast<void>(scene.render(camera));
    EXPECT_FALSE(paint.hasLayerOperations());
    const std::vector<std::uint8_t> unpainted = read(layer);
    ASSERT_NE(unpainted, painted.image.pixels);
    EXPECT_EQ(read(before), unpainted);

    // やり直してから複製、続けて取り消し（どれも同じフレームで頼む）
    changes.front()->redo();
    const ppa3d::core::LayerId after = duplicate();
    changes.front()->undo();
    static_cast<void>(scene.render(camera));
    EXPECT_EQ(read(after), painted.image.pixels);
    EXPECT_EQ(read(layer), unpainted);
    EXPECT_TRUE(scene.finish());
}

TEST(PaintStrokeTest, StrokePaintsOnlyTheActiveTextureSet)
{
    // 塗るのは、塗る対象のテクスチャセット（#94、ADR-065）の面だけ。
    // 手前の小さな正方形（テクスチャセット 1）を選んで正面から大きなスタンプで塗ると、後ろの正方形
    // （テクスチャセット 0）は白のまま。後ろを選び直して塗ると、後ろの見えている所も赤くなる
    StrokeScene scene(makeOccludedQuad());
    ASSERT_TRUE(scene.bindDocument());
    allocateBaseColor(scene.document());
    const Camera front;
    const StrokeFrame stroke = singleFrameStroke({BrushStamp{.center = project(front,
                                                                               glm::vec3(0.0F)),
                                                             .radius = kHugeRadius}},
                                                 1.0F,
                                                 1.0F);
    const glm::vec3 back_visible{-0.9F, 0.6F, 0.0F};

    ASSERT_TRUE(scene.document().setActiveTextureSet(1));
    static_cast<void>(scene.render(front, stroke));
    Image image = scene.render(front);
    EXPECT_GT(redToGreen(image, project(front, kOccluderCenter)), kPaintedRatio)
        << "the selected texture set is not painted";
    EXPECT_LT(redToGreen(image, project(front, back_visible)), kUnpaintedRatio)
        << "a texture set that is not selected is painted";
    EXPECT_EQ(scene.paintTextures().takeStrokeChanges().size(), 1U);

    ASSERT_TRUE(scene.document().setActiveTextureSet(0));
    static_cast<void>(scene.render(front, stroke));
    image = scene.render(front);
    EXPECT_GT(redToGreen(image, project(front, back_visible)), kPaintedRatio)
        << "the texture set selected next is not painted";
    EXPECT_TRUE(scene.finish());
}
