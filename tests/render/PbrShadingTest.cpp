// メタリック／ラフネスの PBR の表示（#106、F-26、ADR-072）。式は glTF と同じ（shaders/include/pbr.glsl）。
//   実際の GPU を使うので gpu ラベル（CI では lavapipe で実行する。ADR-031）。
//
//   ドキュメントのテクスチャセットのベースの値（ADR-039）で、ラフネス・メタリックを面全体に与えて描く。
//   光は同梱の HDRI の環境光（#107、ADR-073）。前計算の明るさは EnvironmentLightingTest で確かめる。
//   - 球（core::makeSphereModel）を 4 つの組み合わせで描き、基準画像と比べる
//   - 球のハイライト・球全体の平均の色で、式の性質を確かめる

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
#include "render/TestEnvironment.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"

#include <gtest/gtest.h>

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <cmath>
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

/// model を surface で 1 枚描く（光は environment。省くと同梱の HDRI）。
/// Validation Layer などの問題があれば失敗にする
testing::AssertionResult renderSurface(const Model& model,
                                       const Surface& surface,
                                       const Camera& camera,
                                       Image& image,
                                       std::string* gpu_name = nullptr,
                                       const ppa3d::core::EnvironmentImage* environment = nullptr)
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
                                               model,
                                               environment != nullptr
                                                   ? environment
                                                   : &ppa3d::test::studioEnvironment());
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

/// 背景でない画素（モデルが写った所）の色の平均（リニア）
glm::vec3 averageOf(const Image& image)
{
    const auto background = static_cast<std::uint8_t>(
        std::lround(ppa3d::core::linearToSrgb(kReferenceClearColor.r) * kMaxByte));
    glm::vec3 sum(0.0F);
    std::size_t count = 0;
    for (std::size_t pixel = 0; pixel < static_cast<std::size_t>(image.width) * image.height;
         ++pixel) {
        const std::uint8_t red = image.rgba.at(pixel * kBytesPerPixel);
        if (red == background) {
            continue;
        }
        sum += linearAt(image, pixel);
        ++count;
    }
    return count > 0 ? sum / static_cast<float>(count) : glm::vec3(0.0F);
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

TEST(PbrShadingTest, SmootherSurfacesHaveBrighterHighlights)
{
    // 同じ非金属の球で、滑らかなほどハイライト（HDRI のソフトボックスの映り込み）の最も明るい所が明るい
    // （光が狭い範囲に集まる）。トーンマップで明るい所が 1 に寄るので、拡散反射が小さい暗い灰色で比べる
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
    // 赤のベースカラーで、非金属は鏡面反射で光の色（白）が足されて緑・青も明るくなる。
    // 金属は鏡面反射の色がベースカラーなので赤のまま（緑・青は縁の Fresnel の分だけ）。
    // トーンマップは強いハイライトを白へ寄せるので、HDRI ではなく一様な環境（トーンマップがほぼ効かない
    // 明るさ）で照らし、球全体の平均で比べる
    Image dielectric;
    Image metal;
    const Model sphere = ppa3d::core::makeSphereModel();
    constexpr glm::vec3 kRed{1.0F, 0.0F, 0.0F};
    constexpr float kMedium = 0.4F;
    constexpr float kRadiance = 0.5F;
    const ppa3d::core::EnvironmentImage uniform = ppa3d::core::makeUniformEnvironment(
        glm::vec3(kRadiance));
    ASSERT_TRUE(renderSurface(sphere,
                              Surface{.baseColor = kRed, .roughness = kMedium},
                              closeCamera(),
                              dielectric,
                              nullptr,
                              &uniform));
    ASSERT_TRUE(renderSurface(sphere,
                              Surface{.baseColor = kRed, .roughness = kMedium, .metallic = 1.0F},
                              closeCamera(),
                              metal,
                              nullptr,
                              &uniform));
    const glm::vec3 dielectric_mean = averageOf(dielectric);
    const glm::vec3 metal_mean = averageOf(metal);
    // 緑はどちらも小さい（非金属は F0 0.04 の白、金属は縁の Fresnel だけ）ので、差ではなく比で比べる。
    // UHD 730 では非金属が金属の 2 倍ほど
    constexpr float kWhiteRatio = 1.5F;
    EXPECT_GT(dielectric_mean.g, metal_mean.g * kWhiteRatio)
        << "dielectric " << toString(dielectric_mean) << " metal " << toString(metal_mean);
    constexpr float kRedRatio = 10.0F;
    EXPECT_GT(metal_mean.r, metal_mean.g * kRedRatio) << toString(metal_mean);
}

TEST(PbrShadingTest, MetalReflectsTheEnvironmentInItsColor)
{
    // 金属は拡散反射が無いが、環境（HDRI）を金の色で反射するので黒くならない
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
