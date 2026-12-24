// 高さから作る法線（#108、F-24、ADR-013、ADR-074）。式は shaders/include/height_normal.glsl。
//   実際の GPU を使うので gpu ラベル（CI では lavapipe で実行する。ADR-031）。
//
//   高さのレイヤーに値を入れ、テクスチャセットの強さを変えて描く。
//   - 四角形（+Z 向き。U が +X、テクスチャの上が +Y）に傾いた高さを入れ、片側だけが明るい環境で、
//     面が低い側へ傾いて見えること（明るい側へ傾けば明るく、反対なら暗くなる）を、横（タンジェント）と
//     縦（バイタンジェント）の両方で確かめる。強さ 0 なら塗っていないのと同じに見える
//   - 法線のレイヤー（#109、ADR-075）でも同じ向きに照らされ、高さから作った法線がその上に重なること
//   - 円い凸を並べた球を、同梱の HDRI で描き、基準画像と比べる

#include "core/Brush.h"
#include "core/Camera.h"
#include "core/Channel.h"
#include "core/ColorSpace.h"
#include "core/Document.h"
#include "core/Lighting.h"
#include "core/Log.h"
#include "core/Mesh.h"
#include "core/NewDocument.h"
#include "core/Primitives.h"
#include "core/Tangents.h"
#include "render/Image.h"
#include "render/MeshRenderer.h"
#include "render/OffscreenRenderer.h"
#include "render/PaintTextures.h"
#include "render/ReferenceImage.h"
#include "render/TestEnvironment.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"

#include <gtest/gtest.h>

#include <glm/ext/scalar_constants.hpp>
#include <glm/ext/vector_int3.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using ppa3d::core::Camera;
using ppa3d::core::Channel;
using ppa3d::core::Document;
using ppa3d::core::EnvironmentImage;
using ppa3d::core::LogSession;
using ppa3d::core::Model;
using ppa3d::render::MeshRenderer;
using ppa3d::rhi::vk::Device;
using ppa3d::rhi::vk::DeviceDesc;
using ppa3d::rhi::vk::Instance;
using ppa3d::test::describe;
using ppa3d::test::Image;
using ppa3d::test::kReferenceClearColor;
using ppa3d::test::LogCapture;
using ppa3d::test::LogEntry;
using ppa3d::test::OffscreenDesc;
using ppa3d::test::OffscreenRenderer;

constexpr OffscreenDesc kOffscreen{.width = 256, .height = 256};
constexpr std::size_t kBytesPerPixel = 4;
constexpr float kMaxByte = 255.0F;
/// ドキュメントのテクスチャの 1 辺（TextureResolution::Size256）
constexpr std::uint32_t kDocumentSize = 256;
constexpr std::uint32_t kQuadIndexCount = 6;

/// 高さの値の、16bit の最大値と、上位のバイトまでのビット数
constexpr float kMax16 = 65535.0F;
constexpr unsigned kLowByte = 0xFFU;
constexpr unsigned kByteBits = 8U;

/// 片側だけが明るい環境の、明るい側と暗い側の放射輝度
constexpr float kBright = 2.0F;
constexpr float kDark = 0.02F;

/// 高さを入れて描くときの強さ（最大）
constexpr float kStrong = ppa3d::core::kMaxHeightStrength;

/// +Z を向いた一辺 2 の四角形。U が +X、テクスチャの上（V が減る向き）が +Y。タンジェントも計算する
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
    model.materials = {ppa3d::core::Material{.name = "Gray", .baseColor = glm::vec4(1.0F)}};
    ppa3d::core::computeTangents(model.mesh);
    return model;
}

/// 四角形を画面いっぱいに写すカメラ（+Z の側から原点を見る）
Camera quadCamera()
{
    constexpr float kDistance = 2.6F;
    Camera camera;
    camera.position = glm::vec3(0.0F, 0.0F, kDistance);
    return camera;
}

/// 球を大きく写すカメラ（PbrShadingTest と同じ）
Camera sphereCamera()
{
    constexpr float kDistance = 1.6F;
    Camera camera;
    camera.position = glm::vec3(0.0F, 0.0F, kDistance);
    return camera;
}

/// 環境の明るい側
enum class BrightSide : std::uint8_t {
    NegativeX, ///< −X の半分（正距円筒の左半分。u < 0.5）
    PositiveY, ///< +Y の半分（正距円筒の上半分。v < 0.5）
};

/// 片側だけが明るい環境
EnvironmentImage sidedEnvironment(BrightSide side)
{
    constexpr std::uint32_t kWidth = 64;
    constexpr std::uint32_t kHeight = 32;
    EnvironmentImage environment{.width = kWidth, .height = kHeight, .pixels = {}};
    for (std::uint32_t row = 0; row < kHeight; ++row) {
        for (std::uint32_t column = 0; column < kWidth; ++column) {
            const bool bright = side == BrightSide::NegativeX ? column < kWidth / 2
                                                              : row < kHeight / 2;
            environment.pixels.emplace_back(bright ? kBright : kDark);
        }
    }
    return environment;
}

/// 高さのテクスチャ（RG16。不透明）。height(列, 行) は 0〜1（行 0 がテクスチャの上）
std::vector<std::byte> heightTexels(const std::function<float(std::uint32_t, std::uint32_t)>& height)
{
    std::vector<std::byte> texels(static_cast<std::size_t>(kDocumentSize) * kDocumentSize * 4);
    const auto put = [&texels](std::size_t offset, float unit) {
        const auto bits = static_cast<std::uint16_t>(
            std::lround(std::clamp(unit, 0.0F, 1.0F) * kMax16));
        texels.at(offset) = static_cast<std::byte>(bits & kLowByte);
        texels.at(offset + 1) = static_cast<std::byte>(bits >> kByteBits);
    };
    for (std::uint32_t row = 0; row < kDocumentSize; ++row) {
        for (std::uint32_t column = 0; column < kDocumentSize; ++column) {
            const std::size_t offset = ((static_cast<std::size_t>(row) * kDocumentSize) + column)
                                       * 4;
            put(offset, height(column, row));
            put(offset + 2, 1.0F);
        }
    }
    return texels;
}

/// 中央から ±kRampTexels の範囲で、1 テクセルごとに kRampStep ずつ変わる高さ（外は 0・1 で止まる）
constexpr float kRampStep = 0.01F;
constexpr float kHalfLevel = 0.5F;
constexpr float kCenterTexel = static_cast<float>(kDocumentSize) / 2.0F;

float ramp(float offset_from_center)
{
    return kHalfLevel + (offset_from_center * kRampStep);
}

/// 高さの傾き。U が増える向き（+X）に上がる・下がる、テクスチャの上（+Y）に向かって上がる・下がる
enum class Slope : std::uint8_t { RisingToPositiveX, RisingToNegativeX, RisingUp, RisingDown };

std::vector<std::byte> slopeTexels(Slope slope)
{
    return heightTexels([slope](std::uint32_t column, std::uint32_t row) {
        const float right = static_cast<float>(column) + kHalfLevel - kCenterTexel;
        const float upward = kCenterTexel
                             - (static_cast<float>(row) + kHalfLevel); // 行 0 がテクスチャの上
        switch (slope) {
        case Slope::RisingToPositiveX:
            return ramp(right);
        case Slope::RisingToNegativeX:
            return ramp(-right);
        case Slope::RisingUp:
            return ramp(upward);
        case Slope::RisingDown:
            return ramp(-upward);
        }
        return kHalfLevel;
    });
}

/// 円い凸を 8 × 8 個並べた高さ（凸の中心が 1、縁から外が 0.5）
std::vector<std::byte> bumpTexels()
{
    constexpr std::uint32_t kCell = 32;
    constexpr float kRadius = 12.0F;
    return heightTexels([](std::uint32_t column, std::uint32_t row) {
        const glm::vec2 position(static_cast<float>(column % kCell) + 0.5F,
                                 static_cast<float>(row % kCell) + 0.5F);
        const float distance = glm::length(position - glm::vec2(static_cast<float>(kCell) / 2.0F));
        if (distance >= kRadius) {
            return kHalfLevel;
        }
        // 縁で傾きが 0 になるなめらかな凸（cos の山）
        const float along = distance / kRadius;
        return kHalfLevel + (kHalfLevel * kHalfLevel * (1.0F + std::cos(along * glm::pi<float>())));
    });
}

/// 描く内容
struct HeightScene
{
    const Model* model = nullptr;
    const EnvironmentImage* environment = nullptr;
    Camera camera;
    /// 高さのレイヤーの中身（空なら高さを塗らない）
    std::vector<std::byte> height;
    float strength = ppa3d::core::kDefaultHeightStrength;
    glm::vec3 baseColor{0.5F}; // リニア
    float roughness = 1.0F;
    /// 法線のレイヤーの中身（空なら法線を塗らない）
    std::vector<std::byte> normal;
    /// 1 チャンネルだけの表示（無ければマテリアル）
    std::optional<Channel> channel = std::nullopt;
};

/// scene を描く。Validation Layer などの問題があれば失敗にする
testing::AssertionResult renderHeight(const HeightScene& scene,
                                      Image& image,
                                      std::string* gpu_name = nullptr)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        if (gpu_name != nullptr) {
            *gpu_name = device->gpu().name;
        }
        const auto mesh = MeshRenderer::create(*device,
                                               PPA3D_SHADER_DIR,
                                               *scene.model,
                                               scene.environment);
        const ppa3d::core::NewDocumentPlan
            plan{.resolution = ppa3d::core::TextureResolution::Size256,
                 .textureSets = {
                     ppa3d::core::TextureSetPlan{.materialIndex = 0,
                                                 .name = "Surface",
                                                 .initialBaseColor = glm::vec4(scene.baseColor,
                                                                               1.0F)}}};
        Document document = Document::create(plan, "Layer 1");
        ppa3d::core::TextureSet& texture_set = document.textureSets().front();
        texture_set.heightStrength = scene.strength;
        texture_set.baseValues.at(ppa3d::core::channelIndex(
            Channel::Roughness)) = glm::vec4(scene.roughness, 0.0F, 0.0F, 1.0F);
        if (!mesh->setDocument(&document)) {
            return testing::AssertionFailure() << "cannot set the document";
        }
        const auto fill = [&](Channel channel, const std::vector<std::byte>& texels) {
            if (texels.empty()) {
                return true;
            }
            ppa3d::core::Layer& layer = texture_set.layers.front();
            layer.allocate(channel);
            auto& paint = mesh->paintTextures();
            const ppa3d::rhi::TextureHandle texture = paint.ensureLayerTexture(layer.id(), channel);
            paint.markDirty(0);
            return texture.valid() && device->uploadTexture(texture, texels);
        };
        if (!fill(Channel::Height, scene.height) || !fill(Channel::Normal, scene.normal)) {
            return testing::AssertionFailure() << "cannot fill the layer";
        }
        {
            // 描画先は renderer より先に破棄する（どちらも device より先）
            OffscreenRenderer offscreen(*device, kOffscreen);
            image = offscreen.render(*mesh,
                                     kReferenceClearColor,
                                     scene.camera,
                                     std::nullopt,
                                     std::nullopt,
                                     scene.channel);
        }
        static_cast<void>(mesh->setDocument(nullptr));
    }
    const std::vector<LogEntry> problems = capture.vulkanProblems();
    if (!problems.empty()) {
        return testing::AssertionFailure() << describe(problems);
    }
    if (image.width != kOffscreen.width || image.height != kOffscreen.height) {
        return testing::AssertionFailure() << "unexpected image size";
    }
    return testing::AssertionSuccess();
}

/// 画面の中央の kCenterPixels 四方の、緑のリニアの値の平均（四角形の中央。高さの傾きがある所）
float centerBrightness(const Image& image)
{
    constexpr std::uint32_t kCenterPixels = 16;
    const std::uint32_t left = (image.width - kCenterPixels) / 2;
    const std::uint32_t top = (image.height - kCenterPixels) / 2;
    float sum = 0.0F;
    for (std::uint32_t row = top; row < top + kCenterPixels; ++row) {
        for (std::uint32_t column = left; column < left + kCenterPixels; ++column) {
            const std::size_t pixel = (static_cast<std::size_t>(row) * image.width) + column;
            sum += ppa3d::core::srgbToLinear(
                static_cast<float>(image.rgba.at((pixel * kBytesPerPixel) + 1)) / kMaxByte);
        }
    }
    return sum / static_cast<float>(kCenterPixels * kCenterPixels);
}

/// 2 枚のいちばん大きな成分の差（0〜255）
int largestDifference(const Image& lhs, const Image& rhs)
{
    int largest = 0;
    for (std::size_t i = 0; i < lhs.rgba.size() && i < rhs.rgba.size(); ++i) {
        largest = std::max(largest, std::abs(static_cast<int>(lhs.rgba.at(i)) - rhs.rgba.at(i)));
    }
    return largest;
}

/// 凸の球の基準画像の許容誤差。球の輪郭のように面を斜めに見る所では、ミップマップの段と異方性フィルタの
/// 選び方が GPU によって違い（ADR-052）、高さの差を傾きに直すとその違いが大きく出る（lavapipe と UHD 730 で
/// 輪郭の 0.17% の画素が最大 46 段違う）。凹凸が出ない・向きが逆などの誤りなら、球の大部分が変わる
constexpr ppa3d::test::ImageTolerance kBumpyReferenceTolerance{.channel = 2, .mismatchRatio = 0.005};

/// 明るさの差の最小（リニア）。傾きで照らされ方が変わったとみなす
constexpr float kLitMargin = 0.02F;

/// slope の高さを入れた四角形を、side が明るい環境で描いた中央の明るさ
testing::AssertionResult quadBrightness(Slope slope,
                                        BrightSide side,
                                        float strength,
                                        float& brightness)
{
    const Model quad = makeQuad();
    const EnvironmentImage environment = sidedEnvironment(side);
    HeightScene scene{.model = &quad,
                      .environment = &environment,
                      .camera = quadCamera(),
                      .height = slopeTexels(slope),
                      .strength = strength,
                      .normal = {}};
    Image image;
    const testing::AssertionResult rendered = renderHeight(scene, image);
    brightness = centerBrightness(image);
    return rendered;
}

/// 高さを塗らずに描いた中央の明るさ
testing::AssertionResult flatBrightness(BrightSide side, float& brightness)
{
    const Model quad = makeQuad();
    const EnvironmentImage environment = sidedEnvironment(side);
    const HeightScene scene{.model = &quad,
                            .environment = &environment,
                            .camera = quadCamera(),
                            .height = {},
                            .strength = ppa3d::core::kDefaultHeightStrength,
                            .normal = {}};
    Image image;
    const testing::AssertionResult rendered = renderHeight(scene, image);
    brightness = centerBrightness(image);
    return rendered;
}

/// direction（度。0 が右、90 が上）へ tilt（度）傾いた法線で埋めたテクスチャ（RGBA8。不透明）
std::vector<std::byte> normalTexels(float direction, float tilt)
{
    const glm::vec3 packed = ppa3d::core::packNormal(
        ppa3d::core::tangentNormal({.direction = direction, .tilt = tilt}));
    const auto byte = [](float unit) {
        return static_cast<std::byte>(std::lround(unit * kMaxByte));
    };
    std::vector<std::byte> texels;
    texels.reserve(static_cast<std::size_t>(kDocumentSize) * kDocumentSize * 4);
    for (std::uint32_t i = 0; i < kDocumentSize * kDocumentSize; ++i) {
        texels.insert(texels.end(), {byte(packed.x), byte(packed.y), byte(packed.z), byte(1.0F)});
    }
    return texels;
}

/// direction へ 30° 傾いた法線を塗った四角形を、side が明るい環境で描いた中央の明るさ
testing::AssertionResult paintedNormalBrightness(BrightSide side, float direction, float& brightness)
{
    constexpr float kTilt = 30.0F;
    const Model quad = makeQuad();
    const EnvironmentImage environment = sidedEnvironment(side);
    const HeightScene scene{.model = &quad,
                            .environment = &environment,
                            .camera = quadCamera(),
                            .height = {},
                            .normal = normalTexels(direction, kTilt)};
    Image image;
    const testing::AssertionResult rendered = renderHeight(scene, image);
    brightness = centerBrightness(image);
    return rendered;
}

/// 向きと、高さの傾き（無ければ高さを塗らない）を入れた四角形の、「法線」だけの表示の中央の色
testing::AssertionResult shownNormal(const std::vector<std::byte>& normal,
                                     std::optional<Slope> slope,
                                     glm::ivec3& color)
{
    const Model quad = makeQuad();
    const EnvironmentImage environment = sidedEnvironment(BrightSide::NegativeX);
    const HeightScene scene{.model = &quad,
                            .environment = &environment,
                            .camera = quadCamera(),
                            .height = slope ? slopeTexels(*slope) : std::vector<std::byte>{},
                            .strength = kStrong,
                            .normal = normal,
                            .channel = Channel::Normal};
    Image image;
    testing::AssertionResult rendered = renderHeight(scene, image);
    if (rendered) {
        const std::size_t center = ((static_cast<std::size_t>(image.height / 2) * image.width)
                                    + (image.width / 2))
                                   * kBytesPerPixel;
        color = {image.rgba.at(center), image.rgba.at(center + 1), image.rgba.at(center + 2)};
    }
    return rendered;
}

/// kRampStep の傾きに最大の強さを掛けた高さの傾き（度）：atan(深さ × 2 × 1 テクセルの差 × テクセル数)
float rampTilt()
{
    const float slope = kStrong * ppa3d::core::kHeightDepthPerStrength * 2.0F * kRampStep
                        * static_cast<float>(kDocumentSize);
    return glm::degrees(std::atan(slope));
}

/// color が、direction へ tilt 傾いた法線の法線マップの色か
testing::AssertionResult isNormalColor(const glm::ivec3& color, float direction, float tilt)
{
    constexpr int kTolerance = 2;
    const glm::vec3 expected = ppa3d::core::packNormal(ppa3d::core::tangentNormal(
                                   {.direction = direction, .tilt = tilt}))
                               * kMaxByte;
    for (int i = 0; i < 3; ++i) {
        if (std::abs(color[i] - static_cast<int>(std::lround(expected[i]))) > kTolerance) {
            return testing::AssertionFailure()
                   << "(" << color.x << ", " << color.y << ", " << color.z << "), expected ("
                   << expected.x << ", " << expected.y << ", " << expected.z << ")";
        }
    }
    return testing::AssertionSuccess();
}

} // namespace

TEST(HeightNormalTest, PaintedNormalTiltsAlongTheTangent)
{
    // 法線チャンネルの向きに面が傾く（ADR-075）。−X の側だけが明るいので、左へ傾けると明るく、右なら暗い
    constexpr float kLeft = 180.0F;
    float flat = 0.0F;
    float left = 0.0F;
    float right = 0.0F;
    ASSERT_TRUE(flatBrightness(BrightSide::NegativeX, flat));
    ASSERT_TRUE(paintedNormalBrightness(BrightSide::NegativeX, kLeft, left));
    ASSERT_TRUE(paintedNormalBrightness(BrightSide::NegativeX, 0.0F, right));
    EXPECT_GT(left, flat + kLitMargin) << "flat " << flat;
    EXPECT_LT(right, flat - kLitMargin) << "flat " << flat;
}

TEST(HeightNormalTest, PaintedNormalTiltsAlongTheBitangent)
{
    // +Y の側だけが明るいので、テクスチャの上へ傾けると明るく、下なら暗い（緑が上の約束）
    constexpr float kUp = 90.0F;
    constexpr float kDown = 270.0F;
    float flat = 0.0F;
    float upward = 0.0F;
    float down = 0.0F;
    ASSERT_TRUE(flatBrightness(BrightSide::PositiveY, flat));
    ASSERT_TRUE(paintedNormalBrightness(BrightSide::PositiveY, kUp, upward));
    ASSERT_TRUE(paintedNormalBrightness(BrightSide::PositiveY, kDown, down));
    EXPECT_GT(upward, flat + kLitMargin) << "flat " << flat;
    EXPECT_LT(down, flat - kLitMargin) << "flat " << flat;
}

TEST(HeightNormalTest, HeightIsReorientedOnTopOfThePaintedNormal)
{
    // 「法線」の表示は、高さから作った法線を法線チャンネルに重ねた最終的な法線（ADR-013、ADR-075）。
    // +X に向かって上がる高さは左（180°）へ傾くので、同じ角度で右へ傾けた法線とは打ち消し合い、
    // 左へ傾けた法線とは角度が足される
    constexpr float kLeft = 180.0F;
    constexpr float kTilt = 20.0F;
    glm::ivec3 color{0};
    ASSERT_TRUE(shownNormal({}, std::nullopt, color));
    EXPECT_TRUE(isNormalColor(color, 0.0F, 0.0F));
    ASSERT_TRUE(shownNormal({}, Slope::RisingToPositiveX, color));
    EXPECT_TRUE(isNormalColor(color, kLeft, rampTilt()));
    ASSERT_TRUE(shownNormal(normalTexels(0.0F, rampTilt()), Slope::RisingToPositiveX, color));
    EXPECT_TRUE(isNormalColor(color, 0.0F, 0.0F));
    ASSERT_TRUE(shownNormal(normalTexels(kLeft, kTilt), Slope::RisingToPositiveX, color));
    EXPECT_TRUE(isNormalColor(color, kLeft, rampTilt() + kTilt));
}

TEST(HeightNormalTest, SlopeAlongTheTangentTiltsTheSurface)
{
    // −X の側だけが明るい。+X に向かって上がる面は −X を向き、明るくなる。−X に向かって上がる面は暗くなる
    float flat = 0.0F;
    ASSERT_TRUE(flatBrightness(BrightSide::NegativeX, flat));
    float toward_light = 0.0F;
    ASSERT_TRUE(
        quadBrightness(Slope::RisingToPositiveX, BrightSide::NegativeX, kStrong, toward_light));
    float away_from_light = 0.0F;
    ASSERT_TRUE(
        quadBrightness(Slope::RisingToNegativeX, BrightSide::NegativeX, kStrong, away_from_light));
    EXPECT_GT(toward_light, flat + kLitMargin) << "flat " << flat;
    EXPECT_LT(away_from_light, flat - kLitMargin) << "flat " << flat;
}

TEST(HeightNormalTest, SlopeAlongTheBitangentTiltsTheSurface)
{
    // +Y の側だけが明るい。テクスチャの上に向かって上がる面は −Y を向き、暗くなる。下に向かって上がる面は明るくなる
    // （バイタンジェントがテクスチャの上を指すこと。法線マップの緑が上の約束。ADR-034）
    float flat = 0.0F;
    ASSERT_TRUE(flatBrightness(BrightSide::PositiveY, flat));
    float rising_up = 0.0F;
    ASSERT_TRUE(quadBrightness(Slope::RisingUp, BrightSide::PositiveY, kStrong, rising_up));
    float rising_down = 0.0F;
    ASSERT_TRUE(quadBrightness(Slope::RisingDown, BrightSide::PositiveY, kStrong, rising_down));
    EXPECT_LT(rising_up, flat - kLitMargin) << "flat " << flat;
    EXPECT_GT(rising_down, flat + kLitMargin) << "flat " << flat;
}

TEST(HeightNormalTest, StrongerStrengthTiltsMore)
{
    // 強さ 0 は塗っていないのと同じ。強くするほど明るい側へ大きく傾く
    float flat = 0.0F;
    ASSERT_TRUE(flatBrightness(BrightSide::NegativeX, flat));
    float none = 0.0F;
    ASSERT_TRUE(quadBrightness(Slope::RisingToPositiveX, BrightSide::NegativeX, 0.0F, none));
    float weak = 0.0F;
    ASSERT_TRUE(quadBrightness(Slope::RisingToPositiveX, BrightSide::NegativeX, 2.0F, weak));
    float strong = 0.0F;
    ASSERT_TRUE(quadBrightness(Slope::RisingToPositiveX, BrightSide::NegativeX, kStrong, strong));
    constexpr float kSameTolerance = 0.002F;
    EXPECT_NEAR(none, flat, kSameTolerance);
    EXPECT_GT(weak, none + (kLitMargin / 4.0F));
    EXPECT_GT(strong, weak + kLitMargin);
}

TEST(HeightNormalTest, StrengthZeroDrawsTheSameAsUnpainted)
{
    // 強さ 0 では、高さを塗っても画素が変わらない（法線を傾けない）
    const Model quad = makeQuad();
    const EnvironmentImage environment = sidedEnvironment(BrightSide::NegativeX);
    const HeightScene flat_scene{.model = &quad,
                                 .environment = &environment,
                                 .camera = quadCamera(),
                                 .height = {},
                                 .strength = ppa3d::core::kDefaultHeightStrength,
                                 .normal = {}};
    Image flat;
    ASSERT_TRUE(renderHeight(flat_scene, flat));
    const HeightScene zero_scene{.model = &quad,
                                 .environment = &environment,
                                 .camera = quadCamera(),
                                 .height = bumpTexels(),
                                 .strength = 0.0F,
                                 .normal = {}};
    Image zero;
    ASSERT_TRUE(renderHeight(zero_scene, zero));
    EXPECT_LE(largestDifference(flat, zero), 1);
}

TEST(HeightNormalTest, BumpySphereMatchesReferenceImage)
{
    // 円い凸を並べた球（強さ 5）。同梱の HDRI で照らす
    const Model sphere = ppa3d::core::makeSphereModel();
    constexpr float kBumpStrength = 5.0F;
    constexpr float kRoughness = 0.4F;
    const HeightScene scene{.model = &sphere,
                            .environment = &ppa3d::test::studioEnvironment(),
                            .camera = sphereCamera(),
                            .height = bumpTexels(),
                            .strength = kBumpStrength,
                            .baseColor = glm::vec3(0.6F),
                            .roughness = kRoughness,
                            .normal = {}};
    Image actual;
    std::string gpu_name;
    ASSERT_TRUE(renderHeight(scene, actual, &gpu_name));
    constexpr std::string_view kName = "height-sphere-bumps";
    if (ppa3d::test::updateReferenceImagesRequested()) {
        const std::filesystem::path reference = ppa3d::test::referenceImagePath(kName);
        ASSERT_TRUE(ppa3d::test::savePng(reference, actual))
            << "cannot write " << reference.string();
        GTEST_SKIP() << "Updated the reference image with " << gpu_name << ": "
                     << reference.string();
    }
    EXPECT_TRUE(ppa3d::test::matchesReference(kName, actual, gpu_name, kBumpyReferenceTolerance));
}
