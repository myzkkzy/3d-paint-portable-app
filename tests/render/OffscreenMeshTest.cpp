// オフスクリーンに描いた立方体を基準画像と比べる（#31、ADR-025）。
//   カメラの行列（UBO と descriptor）・頂点とインデックスのバッファ・深度テスト・背面カリングを
//   まとめて確かめる。実際の GPU を使うので gpu ラベル（CI では lavapipe で実行する。ADR-031）。
//   基準画像の作り直しは render/ReferenceImage.h
//
//   正しく描けていれば、斜め上から見た立方体の 3 面（+X 赤・+Y 緑・+Z 青）だけが見え、
//   同梱の HDRI の環境光（#107、ADR-073）で、面の向きごとに明るさが違う。
//   カリングや投影の向きを間違えると、奥の面（水色・紫・黄）が見えたり、上下が逆になったりする

#include "core/Brush.h"
#include "core/Camera.h"
#include "core/Channel.h"
#include "core/Lighting.h"
#include "core/Log.h"
#include "core/Mesh.h"
#include "core/Primitives.h"
#include "io/AssimpImporter.h"
#include "io/IImporter.h"
#include "render/Image.h"
#include "render/MeshRenderer.h"
#include "render/OffscreenRenderer.h"
#include "render/ReferenceImage.h"
#include "render/TestEnvironment.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"

#include <gtest/gtest.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using ppa3d::core::Camera;
using ppa3d::core::LogSession;
using ppa3d::render::MeshRenderer;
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

/// アプリの最初のカメラと同じ（app/main.cpp）。斜め上から原点の立方体を見る
Camera obliqueCamera()
{
    const glm::vec3 position{2.0F, 1.5F, 2.5F};
    Camera camera;
    camera.position = position;
    camera.target = glm::vec3(0.0F);
    return camera;
}

/// 明るさの比較の余裕（リニア）。sRGB の 8bit への丸めと GPU ごとの差を見込む
constexpr float kLitMargin = 0.05F;
constexpr float kLitTolerance = 0.02F;
/// 一様な環境の明るさ（トーンマップで 0.04 下げるだけの範囲。#107）
constexpr float kUniformRadiance = 0.5F;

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

/// 横長の描画先（縦横比が投影に効くことも確かめる）
constexpr OffscreenDesc kOffscreen{.width = 320, .height = 240};

} // namespace

TEST(OffscreenMeshTest, CubeMatchesReferenceImage)
{
    LogCapture capture;
    Image actual;
    std::string gpu_name;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        gpu_name = device->gpu().name;
        const auto mesh = MeshRenderer::create(*device,
                                               PPA3D_SHADER_DIR,
                                               ppa3d::core::makeCubeModel(),
                                               &ppa3d::test::studioEnvironment());
        {
            // 描画先は renderer より先に破棄する（どちらも device より先）
            OffscreenRenderer offscreen(*device, kOffscreen);
            actual = offscreen.render(*mesh, kReferenceClearColor, obliqueCamera());
        }
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
    ASSERT_EQ(actual.width, kOffscreen.width);
    ASSERT_EQ(actual.height, kOffscreen.height);

    if (updateReferenceImagesRequested()) {
        const std::filesystem::path reference = referenceImagePath("mesh-cube");
        ASSERT_TRUE(savePng(reference, actual)) << "cannot write " << reference.string();
        GTEST_SKIP() << "Updated the reference image with " << gpu_name << ": "
                     << reference.string();
    }
    EXPECT_TRUE(matchesReference("mesh-cube", actual, gpu_name));
}

TEST(OffscreenMeshTest, LoadedModelWithoutNormalsIsLit)
{
    // 法線の無い glTF（三角形 1 つ。y = 0 の面で上が表）を読み込み、法線を作って光を当てて描けること（#34）
    ppa3d::io::AssimpImporter importer;
    const ppa3d::io::ImportResult result = importer.importModel(
        std::filesystem::path(PPA3D_TEST_ASSET_DIR) / "models" / "no-uv.glb");
    ASSERT_TRUE(result.model.has_value());
    const ppa3d::core::Model& model = *result.model;

    // 三角形の重心を斜め上から見る。一様な環境で照らすので、法線が作れていれば基本色 × 環境の明るさになる
    const glm::vec3 centroid{1.0F / 3.0F, 0.0F, -1.0F / 3.0F};
    const glm::vec3 eye_offset{0.0F, 1.5F, 1.0F};
    Camera camera;
    camera.position = centroid + eye_offset;
    camera.target = centroid;

    LogCapture capture;
    Image actual;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        const ppa3d::core::EnvironmentImage environment = ppa3d::core::makeUniformEnvironment(
            glm::vec3(kUniformRadiance));
        const auto mesh = MeshRenderer::create(*device, PPA3D_SHADER_DIR, model, &environment);
        {
            OffscreenRenderer offscreen(*device, kOffscreen);
            actual = offscreen.render(*mesh, kReferenceClearColor, camera);
        }
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
    ASSERT_EQ(actual.width, kOffscreen.width);
    ASSERT_EQ(actual.height, kOffscreen.height);

    // 画面の中央（重心）は背景ではなく、基本色を環境の明るさで照らした色になる（法線が無いと黒くなる）。
    // 非金属の鏡面反射（F0 0.04 と、斜めから見た分の Fresnel）が少し足されるので、明るい側の許容を広くとる
    const std::size_t center = (static_cast<std::size_t>(actual.height / 2) * actual.width)
                               + (actual.width / 2);
    const std::uint8_t red = actual.rgba.at(center * 4);
    const float base = model.materials.front().baseColor.r;
    const float expected = ppa3d::core::toneMapPbrNeutral(glm::vec3(base * kUniformRadiance)).r;
    EXPECT_GT(linearFromSrgb8(red), kReferenceClearColor.r + kLitMargin);
    constexpr float kSpecularAllowance = 0.08F;
    EXPECT_GE(linearFromSrgb8(red), expected - kLitTolerance);
    EXPECT_LE(linearFromSrgb8(red), expected + kSpecularAllowance);
}

TEST(OffscreenMeshTest, SetModelReplacesDrawnModelAndKeepsItOnFailure)
{
    // 「ファイル > 開く」（#35）：描くモデルを差し替える。失敗したら前のモデルを描き続ける
    ppa3d::io::AssimpImporter importer;
    const ppa3d::io::ImportResult quad = importer.importModel(
        std::filesystem::path(PPA3D_TEST_ASSET_DIR) / "models" / "quad.glb");
    ASSERT_TRUE(quad.model.has_value());

    LogCapture capture;
    Image kept;
    Image replaced;
    std::string gpu_name;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        gpu_name = device->gpu().name;
        const auto mesh = MeshRenderer::create(*device,
                                               PPA3D_SHADER_DIR,
                                               ppa3d::core::makeCubeModel(),
                                               &ppa3d::test::studioEnvironment());
        OffscreenRenderer offscreen(*device, kOffscreen);
        // 空のモデルには替えられず、立方体のまま
        EXPECT_FALSE(mesh->setModel(ppa3d::core::Model{}));
        kept = offscreen.render(*mesh, kReferenceClearColor, obliqueCamera());
        // 赤い正方形（xy 平面、+Z 向き）に替えて、+Z の側から見る
        EXPECT_TRUE(mesh->setModel(*quad.model));
        // 色を比べるので、陰の無いベースカラーの表示で描く（PBR の鏡面反射は白を足す。#106）
        replaced = offscreen.render(*mesh,
                                    kReferenceClearColor,
                                    Camera{},
                                    std::nullopt,
                                    std::nullopt,
                                    ppa3d::core::Channel::BaseColor);

        // 空のモデルを断ったときのエラーのログは想定どおり。それ以外（Validation Layer など）は無いこと
        std::vector<LogEntry> problems = capture.vulkanProblems();
        std::erase_if(problems, [](const LogEntry& entry) {
            return entry.message.find("Cannot upload the model") != std::string::npos;
        });
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
    EXPECT_TRUE(matchesReference("mesh-cube", kept, gpu_name));

    ASSERT_EQ(replaced.width, kOffscreen.width);
    const std::size_t center = (static_cast<std::size_t>(replaced.height / 2) * replaced.width)
                               + (replaced.width / 2);
    const float red = linearFromSrgb8(replaced.rgba.at(center * 4));
    const float green = linearFromSrgb8(replaced.rgba.at((center * 4) + 1));
    const float blue = linearFromSrgb8(replaced.rgba.at((center * 4) + 2));
    EXPECT_GT(red, kReferenceClearColor.r + kLitMargin);
    EXPECT_NEAR(green, 0.0F, kLitTolerance);
    EXPECT_NEAR(blue, 0.0F, kLitTolerance);
}

TEST(OffscreenMeshTest, DrawsEachSubmeshWithItsMaterialColor)
{
    // マテリアルごとの区分を、それぞれのマテリアルの色で描く（#74）。
    // x = 0 でつないだ 2 枚の正方形で、左は Left（緑）、右は Right（青）。+Z の側から見る
    ppa3d::io::AssimpImporter importer;
    const ppa3d::io::ImportResult result = importer.importModel(
        std::filesystem::path(PPA3D_TEST_ASSET_DIR) / "models" / "multi-primitive.glb");
    ASSERT_TRUE(result.model.has_value());
    const ppa3d::core::Model& model = *result.model;
    ASSERT_EQ(model.mesh.submeshes.size(), 2U);

    LogCapture capture;
    Image actual;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        const auto mesh = MeshRenderer::create(*device, PPA3D_SHADER_DIR, model);
        {
            OffscreenRenderer offscreen(*device, kOffscreen);
            // 色を比べるので、陰の無いベースカラーの表示で描く（PBR の鏡面反射は白を足す。#106）
            actual = offscreen.render(*mesh,
                                      kReferenceClearColor,
                                      Camera{},
                                      std::nullopt,
                                      std::nullopt,
                                      ppa3d::core::Channel::BaseColor);
        }
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
    ASSERT_EQ(actual.width, kOffscreen.width);
    ASSERT_EQ(actual.height, kOffscreen.height);

    // 画面の中央の行で、中央から左右に 1/8 の幅だけ離れた画素（どちらも正方形の中）
    const auto linear_at = [&](std::uint32_t column) {
        const std::size_t pixel = (static_cast<std::size_t>(actual.height / 2) * actual.width)
                                  + column;
        return glm::vec3(linearFromSrgb8(actual.rgba.at(pixel * 4)),
                         linearFromSrgb8(actual.rgba.at((pixel * 4) + 1)),
                         linearFromSrgb8(actual.rgba.at((pixel * 4) + 2)));
    };
    constexpr std::uint32_t kEighth = 8;
    const glm::vec3 left = linear_at((actual.width / 2) - (actual.width / kEighth));
    const glm::vec3 right = linear_at((actual.width / 2) + (actual.width / kEighth));
    EXPECT_NEAR(left.r, 0.0F, kLitTolerance);
    EXPECT_GT(left.g, kReferenceClearColor.g + kLitMargin);
    EXPECT_NEAR(left.b, 0.0F, kLitTolerance);
    EXPECT_NEAR(right.r, 0.0F, kLitTolerance);
    EXPECT_NEAR(right.g, 0.0F, kLitTolerance);
    EXPECT_GT(right.b, kReferenceClearColor.b + kLitMargin);
}

/// 色付きの直方体（#75）を glTF・OBJ・FBX（Y-up・m と Z-up・cm）で読み込み、斜め上から描く。
/// どの形式も同じ基準画像 mesh-color-cuboid と一致する（赤・緑・青の 3 面だけが見え、灰色の面は見えない）。
/// 基準画像を作り直すときは、glTF（最初のパラメータ）で書き出す
class SameCuboidLookInEachFormatTest : public ::testing::TestWithParam<std::string_view>
{};

TEST_P(SameCuboidLookInEachFormatTest, MatchesReferenceImage)
{
    ppa3d::io::AssimpImporter importer;
    const ppa3d::io::ImportResult result = importer.importModel(
        std::filesystem::path(PPA3D_TEST_ASSET_DIR) / "models" / GetParam());
    ASSERT_TRUE(result.model.has_value()) << result.error.detail;
    const ppa3d::core::Model& model = *result.model;

    LogCapture capture;
    Image actual;
    std::string gpu_name;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        gpu_name = device->gpu().name;
        const auto mesh = MeshRenderer::create(*device, PPA3D_SHADER_DIR, model);
        {
            OffscreenRenderer offscreen(*device, kOffscreen);
            actual = offscreen.render(*mesh, kReferenceClearColor, obliqueCamera());
        }
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
    ASSERT_EQ(actual.width, kOffscreen.width);
    ASSERT_EQ(actual.height, kOffscreen.height);

    constexpr std::string_view kReference = "mesh-color-cuboid";
    if (updateReferenceImagesRequested() && GetParam().ends_with(".glb")) {
        const std::filesystem::path reference = referenceImagePath(kReference);
        ASSERT_TRUE(savePng(reference, actual)) << "cannot write " << reference.string();
        GTEST_SKIP() << "Updated the reference image with " << gpu_name << ": "
                     << reference.string();
    }
    EXPECT_TRUE(matchesReference(kReference, actual, gpu_name));
}

INSTANTIATE_TEST_SUITE_P(
    Formats,
    SameCuboidLookInEachFormatTest,
    ::testing::Values(
        "color-cuboid.glb", "color-cuboid.obj", "color-cuboid.fbx", "color-cuboid-zup-cm.fbx"),
    [](const ::testing::TestParamInfo<std::string_view>& info) {
        std::string name(info.param);
        std::ranges::replace_if(name, [](char letter) { return letter == '.' || letter == '-'; }, '_');
        return name;
    });

namespace {

/// 画素（column, row）の RGB（0〜255）
glm::ivec3 pixelAt(const Image& image, std::uint32_t column, std::uint32_t row)
{
    const std::size_t pixel = (static_cast<std::size_t>(row) * image.width) + column;
    return {image.rgba.at(pixel * 4),
            image.rgba.at((pixel * 4) + 1),
            image.rgba.at((pixel * 4) + 2)};
}

/// cursor を付けたときと付けないときの quad.glb（赤い正方形を +Z の側から見る）を描く
struct CursorImages
{
    Image plain;
    Image withCursor;
};

CursorImages renderQuadWithCursor(const ppa3d::core::BrushCursor& cursor)
{
    ppa3d::io::AssimpImporter importer;
    const ppa3d::io::ImportResult quad = importer.importModel(
        std::filesystem::path(PPA3D_TEST_ASSET_DIR) / "models" / "quad.glb");
    if (!quad.model) {
        ADD_FAILURE() << "cannot load quad.glb";
        return {};
    }
    LogCapture capture;
    CursorImages images;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        const auto mesh = MeshRenderer::create(*device, PPA3D_SHADER_DIR, *quad.model);
        OffscreenRenderer offscreen(*device, kOffscreen);
        images.plain = offscreen.render(*mesh, kReferenceClearColor, Camera{});
        images.withCursor = offscreen.render(*mesh, kReferenceClearColor, Camera{}, cursor);
    }
    const std::vector<LogEntry> problems = capture.vulkanProblems();
    EXPECT_TRUE(problems.empty()) << describe(problems);
    return images;
}

/// 中心が描画先の真ん中にあるカーソル
ppa3d::core::BrushCursor centeredCursor(float radius)
{
    constexpr float kLineWidth = 2.0F;
    constexpr float kHalf = 0.5F;
    const glm::vec2 size{static_cast<float>(kOffscreen.width),
                         static_cast<float>(kOffscreen.height)};
    return ppa3d::core::BrushCursor{.center = size * kHalf,
                                    .radius = radius,
                                    .lineWidth = kLineWidth};
}

/// 画素（column, row）が白い（輪の線の上）
::testing::AssertionResult isWhiteAt(const Image& image, std::uint32_t column, std::uint32_t row)
{
    constexpr int kWhite = 240;
    const glm::ivec3 color = pixelAt(image, column, row);
    if (color.r >= kWhite && color.g >= kWhite && color.b >= kWhite) {
        return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure() << "(" << column << ", " << row << ") is (" << color.r
                                         << ", " << color.g << ", " << color.b << ")";
}

/// 画素（column, row）がカーソルを付けても変わらない
::testing::AssertionResult isUnchangedAt(const CursorImages& images,
                                         std::uint32_t column,
                                         std::uint32_t row)
{
    if (pixelAt(images.withCursor, column, row) == pixelAt(images.plain, column, row)) {
        return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure() << "(" << column << ", " << row << ") changed";
}

} // namespace

TEST(OffscreenMeshTest, BrushCursorDrawsARingOnTheSurface)
{
    // ブラシカーソル（#80、ADR-042）：画面上の円周の画素は白くなり、円の中と外は変わらない
    constexpr std::uint32_t kRadius = 30;
    const CursorImages images = renderQuadWithCursor(centeredCursor(static_cast<float>(kRadius)));
    ASSERT_EQ(images.withCursor.width, kOffscreen.width);
    ASSERT_EQ(images.plain.width, kOffscreen.width);

    const std::uint32_t center_x = kOffscreen.width / 2;
    const std::uint32_t center_y = kOffscreen.height / 2;
    EXPECT_TRUE(isWhiteAt(images.withCursor, center_x + kRadius, center_y));
    EXPECT_TRUE(isWhiteAt(images.withCursor, center_x - kRadius, center_y));
    EXPECT_TRUE(isWhiteAt(images.withCursor, center_x, center_y + kRadius));
    EXPECT_TRUE(isWhiteAt(images.withCursor, center_x, center_y - kRadius));
    // 中心と、縁の外（半径の半分・1.5 倍）は塗った面の色のまま
    constexpr std::uint32_t kInside = kRadius / 2;
    constexpr std::uint32_t kOutside = kRadius + (kRadius / 2);
    EXPECT_TRUE(isUnchangedAt(images, center_x, center_y));
    EXPECT_TRUE(isUnchangedAt(images, center_x + kInside, center_y));
    EXPECT_TRUE(isUnchangedAt(images, center_x + kOutside, center_y));
}

TEST(OffscreenMeshTest, BrushCursorIsOnlyDrawnOnTheModel)
{
    // 円がモデルの外にはみ出しても、背景（モデルの無い画素）には描かない。
    // 正方形は画面の高さの約半分（半分の幅が約 58 ピクセル、角まで約 82 ピクセル）なので、
    // 半径 70 の円は、辺の近くでは背景を、角の近くでは正方形の上を通る
    constexpr std::uint32_t kRadius = 70;
    const CursorImages images = renderQuadWithCursor(centeredCursor(static_cast<float>(kRadius)));
    ASSERT_EQ(images.withCursor.rgba.size(), images.plain.rgba.size());

    const glm::ivec3 background = pixelAt(images.plain, 0, 0);
    // 円が背景を通っていること（真上の円周の画素は背景）
    EXPECT_EQ(pixelAt(images.plain, kOffscreen.width / 2, (kOffscreen.height / 2) - kRadius),
              background);
    std::size_t changed_background_pixels = 0;
    std::size_t changed_model_pixels = 0;
    for (std::uint32_t row = 0; row < kOffscreen.height; ++row) {
        for (std::uint32_t column = 0; column < kOffscreen.width; ++column) {
            const glm::ivec3 before = pixelAt(images.plain, column, row);
            if (pixelAt(images.withCursor, column, row) == before) {
                continue;
            }
            ++(before == background ? changed_background_pixels : changed_model_pixels);
        }
    }
    EXPECT_GT(changed_model_pixels, 0U);
    EXPECT_EQ(changed_background_pixels, 0U);
}
