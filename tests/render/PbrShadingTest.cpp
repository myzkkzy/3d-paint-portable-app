// メタリック／ラフネスの PBR の表示（#106、F-26、ADR-072）。式は glTF と同じ（shaders/include/pbr.glsl）。
//   実際の GPU を使うので gpu ラベル（CI では lavapipe で実行する。ADR-031）。
//
//   ドキュメントのテクスチャセットのベースの値（ADR-039）で、ラフネス・メタリックを面全体に与えて描く。
//   - 球（core::makeSphereModel）を 4 つの組み合わせで描き、基準画像と比べる
//   - 光に正対する正方形・球のハイライトの画素の値で、式の性質を確かめる

#include "core/Camera.h"
#include "core/Channel.h"
#include "core/ColorSpace.h"
#include "core/Document.h"
#include "core/Lighting.h"
#include "core/Log.h"
#include "core/Mesh.h"
#include "core/NewDocument.h"
#include "core/Primitives.h"
#include "render/Image.h"
#include "render/MeshRenderer.h"
#include "render/OffscreenRenderer.h"
#include "render/ReferenceImage.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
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
using ppa3d::test::kReferenceClearColor;
using ppa3d::test::LogCapture;
using ppa3d::test::LogEntry;
using ppa3d::test::OffscreenDesc;
using ppa3d::test::OffscreenRenderer;

constexpr OffscreenDesc kOffscreen{.width = 256, .height = 256};
constexpr std::size_t kBytesPerPixel = 4;
constexpr float kMaxByte = 255.0F;
/// ラフネスの既定（core::defaultChannelValues と同じ）
constexpr float kDefaultRoughness = 0.5F;

/// 金（glTF のサンプルなどで使われる、リニアの反射率）
constexpr glm::vec3 kGold{1.0F, 0.766F, 0.336F};
constexpr float kRough = 0.8F;
constexpr float kSmooth = 0.2F;

/// 球を大きく写すカメラ（+Z の側の近くから原点を見る。球は画面の 7 割ほど）
Camera closeCamera()
{
    constexpr float kDistance = 1.6F;
    Camera camera;
    camera.position = glm::vec3(0.0F, 0.0F, kDistance);
    return camera;
}

/// 原点を中心にした一辺 2 の正方形（+Z 向き）。マテリアルは白 1 つ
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
    constexpr std::uint32_t kIndexCount = 6;
    model.mesh.submeshes = {
        ppa3d::core::Submesh{.firstIndex = 0, .indexCount = kIndexCount, .materialIndex = 0}};
    model.materials = {ppa3d::core::Material{.name = "White", .baseColor = glm::vec4(1.0F)}};
    return model;
}

/// 面全体のマテリアルの値
struct Surface
{
    glm::vec3 baseColor{1.0F}; // リニア
    float roughness = kDefaultRoughness;
    float metallic = 0.0F;
};

/// テクスチャセット 1 つ（マテリアル 0）のドキュメント。ラフネス・メタリックはベースの値で与える
Document makeDocument(const Surface& surface)
{
    const ppa3d::core::NewDocumentPlan
        plan{.resolution = ppa3d::core::TextureResolution::Size256,
             .textureSets = {
                 ppa3d::core::TextureSetPlan{.materialIndex = 0,
                                             .name = "Surface",
                                             .initialBaseColor = glm::vec4(surface.baseColor,
                                                                           1.0F)}}};
    Document document = Document::create(plan, "Layer 1");
    auto& base_values = document.textureSets().front().baseValues;
    base_values.at(ppa3d::core::channelIndex(
        Channel::Roughness)) = glm::vec4(surface.roughness, 0.0F, 0.0F, 1.0F);
    base_values.at(ppa3d::core::channelIndex(
        Channel::Metallic)) = glm::vec4(surface.metallic, 0.0F, 0.0F, 1.0F);
    return document;
}

/// model を surface で 1 枚描く。Validation Layer などの問題があれば失敗にする
testing::AssertionResult renderSurface(const Model& model,
                                       const Surface& surface,
                                       const Camera& camera,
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
        const auto mesh = MeshRenderer::create(*device, PPA3D_SHADER_DIR, model);
        Document document = makeDocument(surface);
        if (!mesh->setDocument(&document)) {
            return testing::AssertionFailure() << "cannot set the document";
        }
        {
            // 描画先は renderer より先に破棄する（どちらも device より先）
            OffscreenRenderer offscreen(*device, kOffscreen);
            image = offscreen.render(*mesh, kReferenceClearColor, camera);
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

/// 画素の色（リニア）
glm::vec3 linearAt(const Image& image, std::size_t pixel)
{
    const auto component = [&](std::size_t offset) {
        return ppa3d::core::srgbToLinear(
            static_cast<float>(image.rgba.at((pixel * kBytesPerPixel) + offset)) / kMaxByte);
    };
    return {component(0), component(1), component(2)};
}

/// 画面の中央の画素の色（リニア）
glm::vec3 centerOf(const Image& image)
{
    return linearAt(image,
                    (static_cast<std::size_t>(image.height / 2) * image.width) + (image.width / 2));
}

/// いちばん明るい画素の色（リニア。明るさは 3 成分の和）
glm::vec3 brightestOf(const Image& image)
{
    glm::vec3 brightest(0.0F);
    for (std::size_t pixel = 0; pixel < static_cast<std::size_t>(image.width) * image.height;
         ++pixel) {
        const glm::vec3 color = linearAt(image, pixel);
        if (color.r + color.g + color.b > brightest.r + brightest.g + brightest.b) {
            brightest = color;
        }
    }
    return brightest;
}

std::string toString(const glm::vec3& color)
{
    return "(" + std::to_string(color.r) + ", " + std::to_string(color.g) + ", "
           + std::to_string(color.b) + ")";
}

/// 基準画像の 1 つの組み合わせ
struct SphereCase
{
    const char* name;
    Surface surface;
};

class PbrSphereTest : public ::testing::TestWithParam<SphereCase>
{};

} // namespace

TEST_P(PbrSphereTest, MatchesReferenceImage)
{
    // 球を 4 つの組み合わせ（非金属・金属 × 粗い・滑らか）で描き、基準画像と比べる。
    // 滑らかなほどハイライトが小さく明るい。金属はハイライトがベースカラーの色になり、拡散反射が無い
    const SphereCase& sphere_case = GetParam();
    Image actual;
    std::string gpu_name;
    ASSERT_TRUE(renderSurface(ppa3d::core::makeSphereModel(),
                              sphere_case.surface,
                              closeCamera(),
                              actual,
                              &gpu_name));
    const std::string name = std::string("pbr-sphere-") + sphere_case.name;
    if (ppa3d::test::updateReferenceImagesRequested()) {
        const std::filesystem::path reference = ppa3d::test::referenceImagePath(name);
        ASSERT_TRUE(ppa3d::test::savePng(reference, actual))
            << "cannot write " << reference.string();
        GTEST_SKIP() << "Updated the reference image with " << gpu_name << ": "
                     << reference.string();
    }
    EXPECT_TRUE(ppa3d::test::matchesReference(name, actual, gpu_name));
}

INSTANTIATE_TEST_SUITE_P(
    Surfaces,
    PbrSphereTest,
    ::testing::Values(
        SphereCase{.name = "dielectric-rough",
                   .surface = {.baseColor = kGold, .roughness = kRough, .metallic = 0.0F}},
        SphereCase{.name = "dielectric-smooth",
                   .surface = {.baseColor = kGold, .roughness = kSmooth, .metallic = 0.0F}},
        SphereCase{.name = "metal-rough",
                   .surface = {.baseColor = kGold, .roughness = kRough, .metallic = 1.0F}},
        SphereCase{.name = "metal-smooth",
                   .surface = {.baseColor = kGold, .roughness = kSmooth, .metallic = 1.0F}}),
    [](const ::testing::TestParamInfo<SphereCase>& info) {
        std::string name = info.param.name;
        std::erase(name, '-');
        return name;
    });

TEST(PbrShadingTest, RoughWhiteDielectricKeepsThePreviousBrightness)
{
    // 光に正対に近い、白くて粗い非金属の面は、PBR にする前（Lambert：環境光 + 平行光源 × N·L。ADR-028）と
    // ほぼ同じ明るさになる（拡散反射は Fresnel の分 4% ほど暗く、鏡面反射が少し足される）
    Image actual;
    const Camera camera;
    ASSERT_TRUE(renderSurface(makeQuad(), Surface{.roughness = 1.0F}, camera, actual));
    const ppa3d::core::ViewLighting lighting = ppa3d::core::viewLighting(camera);
    const float lambert = lighting.ambient
                          + (lighting.directional
                             * glm::dot(glm::vec3(0.0F, 0.0F, 1.0F), lighting.directionToLight));
    constexpr float kTolerance = 0.03F;
    const glm::vec3 center = centerOf(actual);
    for (int i = 0; i < 3; ++i) {
        EXPECT_NEAR(center[i], lambert, kTolerance) << "component " << i;
    }
}

TEST(PbrShadingTest, SmootherSurfacesHaveBrighterHighlights)
{
    // 同じ非金属の球で、滑らかなほどハイライトの最も明るい所が明るい（光が狭い範囲に集まる）。
    // トーンマップが無く 1 で切れるので、拡散反射が小さい暗い灰色で比べる
    Image rough;
    Image smooth;
    const Model sphere = ppa3d::core::makeSphereModel();
    constexpr glm::vec3 kDarkGray(0.18F);
    ASSERT_TRUE(renderSurface(sphere,
                              Surface{.baseColor = kDarkGray, .roughness = kRough},
                              closeCamera(),
                              rough));
    ASSERT_TRUE(renderSurface(sphere,
                              Surface{.baseColor = kDarkGray, .roughness = kSmooth},
                              closeCamera(),
                              smooth));
    const glm::vec3 rough_peak = brightestOf(rough);
    const glm::vec3 smooth_peak = brightestOf(smooth);
    constexpr float kMargin = 0.1F;
    EXPECT_GT(smooth_peak.g, rough_peak.g + kMargin)
        << "rough " << toString(rough_peak) << " smooth " << toString(smooth_peak);
}

TEST(PbrShadingTest, MetalHighlightsTakeTheBaseColor)
{
    // 赤のベースカラーで、非金属のハイライトは光の色（白）が足されて緑・青も明るくなる。
    // 金属のハイライトは赤のまま（鏡面反射の色がベースカラー）
    Image dielectric;
    Image metal;
    const Model sphere = ppa3d::core::makeSphereModel();
    constexpr glm::vec3 kRed{1.0F, 0.0F, 0.0F};
    constexpr float kMedium = 0.4F;
    ASSERT_TRUE(renderSurface(sphere,
                              Surface{.baseColor = kRed, .roughness = kMedium},
                              closeCamera(),
                              dielectric));
    ASSERT_TRUE(renderSurface(sphere,
                              Surface{.baseColor = kRed, .roughness = kMedium, .metallic = 1.0F},
                              closeCamera(),
                              metal));
    const glm::vec3 dielectric_peak = brightestOf(dielectric);
    const glm::vec3 metal_peak = brightestOf(metal);
    constexpr float kMargin = 0.1F;
    EXPECT_GT(dielectric_peak.g, metal_peak.g + kMargin)
        << "dielectric " << toString(dielectric_peak) << " metal " << toString(metal_peak);
    EXPECT_GT(metal_peak.r, metal_peak.g + kMargin) << toString(metal_peak);
}

TEST(PbrShadingTest, MetalReflectsTheAmbientLightInItsColor)
{
    // 金属は拡散反射が無いが、環境光を金の色で反射するので黒くならない（IBL の #107 までの仮の環境光）
    Image metal;
    ASSERT_TRUE(renderSurface(ppa3d::core::makeSphereModel(),
                              Surface{.baseColor = kGold, .roughness = kRough, .metallic = 1.0F},
                              closeCamera(),
                              metal));
    const glm::vec3 center = centerOf(metal);
    constexpr float kVisible = 0.1F;
    EXPECT_GT(center.r, kVisible) << toString(center);
    EXPECT_GT(center.r, center.b) << toString(center);
}
