// 環境光（HDRI）の IBL の前計算と表示（#107、F-26、ADR-073）。
//   実際の GPU を使うので gpu ラベル（CI では lavapipe で実行する。ADR-031）。
//
//   - 一様な環境（ホワイトファーネス）：白い非金属は環境と同じ明るさ、白い金属は BRDF の表の A + B の明るさになる
//     （拡散反射・鏡面反射の前計算の明るさが正しいこと）
//   - BRDF の表：GPU で作った表を読み戻し、CPU で半球を細かく区切って積分した値と比べる
//   - 環境の回転：片側だけ明るい環境で、回すと照らされる側が入れ替わる
//   - 前計算の時間：最初のフレーム（前計算あり）と次のフレームの時間を測って出す（オンボード GPU の確認用）

#include "render/EnvironmentLighting.h"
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
#include "rhi/Types.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"

#include <gtest/gtest.h>

#include <glm/ext/scalar_constants.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/packing.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace {

using ppa3d::core::Camera;
using ppa3d::core::Channel;
using ppa3d::core::Document;
using ppa3d::core::EnvironmentImage;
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
using ppa3d::test::OffscreenDesc;
using ppa3d::test::OffscreenRenderer;

constexpr OffscreenDesc kOffscreen{.width = 256, .height = 256};
constexpr std::size_t kBytesPerPixel = 4;
constexpr float kMaxByte = 255.0F;
constexpr float kPi = glm::pi<float>();

/// 一様な環境の明るさ（トーンマップで 0.04 下げるだけの範囲）
constexpr float kFurnaceRadiance = 0.5F;

/// 面全体のマテリアルの値
struct Surface
{
    glm::vec3 baseColor{1.0F}; // リニア
    float roughness = 1.0F;
    float metallic = 0.0F;
};

/// 球を大きく写すカメラ（+Z の側から原点を見る）
Camera closeCamera()
{
    constexpr float kDistance = 1.6F;
    Camera camera;
    camera.position = glm::vec3(0.0F, 0.0F, kDistance);
    return camera;
}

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

/// 球を environment で照らし、surface で 1 枚描く。Validation Layer などの問題があれば失敗にする
testing::AssertionResult renderSphere(const EnvironmentImage& environment,
                                      const Surface& surface,
                                      float rotation,
                                      Image& image)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        const auto mesh = MeshRenderer::create(*device,
                                               PPA3D_SHADER_DIR,
                                               ppa3d::core::makeSphereModel(),
                                               &environment);
        Document document = makeDocument(surface);
        if (!mesh->setDocument(&document)) {
            return testing::AssertionFailure() << "cannot set the document";
        }
        {
            OffscreenRenderer offscreen(*device, kOffscreen);
            image = offscreen.render(*mesh,
                                     kReferenceClearColor,
                                     closeCamera(),
                                     std::nullopt,
                                     std::nullopt,
                                     std::nullopt,
                                     rotation);
        }
        static_cast<void>(mesh->setDocument(nullptr));
    }
    const std::vector<LogEntry> problems = capture.vulkanProblems();
    if (!problems.empty()) {
        return testing::AssertionFailure() << describe(problems);
    }
    return testing::AssertionSuccess();
}

/// 画素 (x, y) の色（リニア）
glm::vec3 linearAt(const Image& image, std::uint32_t x_pos, std::uint32_t y_pos)
{
    const std::size_t pixel = (static_cast<std::size_t>(y_pos) * image.width) + x_pos;
    const auto component = [&](std::size_t offset) {
        return ppa3d::core::srgbToLinear(
            static_cast<float>(image.rgba.at((pixel * kBytesPerPixel) + offset)) / kMaxByte);
    };
    return {component(0), component(1), component(2)};
}

std::string toString(const glm::vec3& color)
{
    return "(" + std::to_string(color.r) + ", " + std::to_string(color.g) + ", "
           + std::to_string(color.b) + ")";
}

/// 球の上の画素の位置（画面の中央からの割合。球は画面の 7 割ほどに写る）
struct SpherePoint
{
    float x;
    float y;
};

/// 中央・左右・上下の点（縁に近すぎない所）
constexpr std::array kSpherePoints{SpherePoint{.x = 0.0F, .y = 0.0F},
                                   SpherePoint{.x = -0.4F, .y = 0.0F},
                                   SpherePoint{.x = 0.4F, .y = 0.0F},
                                   SpherePoint{.x = 0.0F, .y = -0.4F},
                                   SpherePoint{.x = 0.0F, .y = 0.4F}};

glm::vec3 sphereColor(const Image& image, const SpherePoint& point)
{
    constexpr float kRadiusFraction = 0.35F; // 画面の幅に対する、写った球の半径
    const auto x_pos = static_cast<std::uint32_t>(
        (static_cast<float>(image.width) * 0.5F)
        + (point.x * kRadiusFraction * static_cast<float>(image.width)));
    const auto y_pos = static_cast<std::uint32_t>(
        (static_cast<float>(image.height) * 0.5F)
        + (point.y * kRadiusFraction * static_cast<float>(image.height)));
    return linearAt(image, x_pos, y_pos);
}

// --- BRDF の表の CPU の参照値（shaders/include/pbr.glsl・brdf_lut.frag と同じ式を、半球を区切って積分する）

float distributionGgx(float n_dot_h, float alpha2)
{
    const float denominator = (n_dot_h * n_dot_h * (alpha2 - 1.0F)) + 1.0F;
    return alpha2 / (kPi * denominator * denominator);
}

float visibilitySmithGgx(float n_dot_l, float n_dot_v, float alpha2)
{
    const float view = n_dot_l * std::sqrt((n_dot_v * n_dot_v * (1.0F - alpha2)) + alpha2);
    const float light = n_dot_v * std::sqrt((n_dot_l * n_dot_l * (1.0F - alpha2)) + alpha2);
    constexpr float kHalf = 0.5F;
    return kHalf / (view + light);
}

/// BRDF の表の位置
struct TableCoordinate
{
    float nDotV;
    float roughness;
};

/// N·V・ラフネスの (A, B)。光の向きを θ・φ の格子に区切って足す
glm::vec2 referenceBrdf(const TableCoordinate& coordinate)
{
    const float n_dot_v = coordinate.nDotV;
    const float roughness = coordinate.roughness;
    constexpr float kMinRoughness = 0.045F;
    const float alpha = std::max(roughness, kMinRoughness) * std::max(roughness, kMinRoughness);
    const float alpha2 = alpha * alpha;
    const glm::vec3 to_view{std::sqrt(1.0F - (n_dot_v * n_dot_v)), 0.0F, n_dot_v};
    constexpr int kThetaSteps = 768;
    constexpr int kPhiSteps = 768;
    const float d_theta = (kPi * 0.5F) / static_cast<float>(kThetaSteps);
    const float d_phi = (2.0F * kPi) / static_cast<float>(kPhiSteps);
    glm::dvec2 sum(0.0);
    for (int theta_step = 0; theta_step < kThetaSteps; ++theta_step) {
        const float theta = (static_cast<float>(theta_step) + 0.5F) * d_theta;
        for (int phi_step = 0; phi_step < kPhiSteps; ++phi_step) {
            const float phi = (static_cast<float>(phi_step) + 0.5F) * d_phi;
            const glm::vec3 to_light{std::sin(theta) * std::cos(phi),
                                     std::sin(theta) * std::sin(phi),
                                     std::cos(theta)};
            const glm::vec3 half_vector = glm::normalize(to_light + to_view);
            const float n_dot_l = to_light.z;
            const float n_dot_h = half_vector.z;
            const float v_dot_h = glm::dot(to_view, half_vector);
            const float brdf = distributionGgx(n_dot_h, alpha2)
                               * visibilitySmithGgx(n_dot_l, n_dot_v, alpha2) * n_dot_l
                               * std::sin(theta) * d_theta * d_phi;
            const float fresnel = std::pow(1.0F - v_dot_h, 5.0F);
            sum += glm::dvec2((1.0F - fresnel) * brdf, fresnel * brdf);
        }
    }
    const glm::vec2 result(sum);
    return result;
}

/// texture を読み戻す（読めるまで繰り返し調べる。読めなければ空）
std::vector<std::byte> readTexture(Device& device,
                                   ppa3d::rhi::TextureHandle texture,
                                   std::size_t bytes)
{
    using ppa3d::rhi::ReadbackStatus;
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

} // namespace

TEST(EnvironmentLightingTest, WhiteDielectricInAUniformEnvironmentMatchesTheEnvironment)
{
    // 白い非金属は、鏡面反射で返した分を拡散反射から除くので、合わせて環境と同じ明るさになる
    // （拡散反射の環境も鏡面反射の環境も、一様な環境ではその明るさになる）
    const EnvironmentImage environment = ppa3d::core::makeUniformEnvironment(
        glm::vec3(kFurnaceRadiance));
    const float expected = ppa3d::core::toneMapPbrNeutral(glm::vec3(kFurnaceRadiance)).r;
    constexpr float kTolerance = 0.02F;
    for (const float roughness : {0.1F, 0.5F, 1.0F}) {
        Image actual;
        ASSERT_TRUE(renderSphere(environment, Surface{.roughness = roughness}, 0.0F, actual));
        for (const SpherePoint& point : kSpherePoints) {
            const glm::vec3 color = sphereColor(actual, point);
            for (int i = 0; i < 3; ++i) {
                EXPECT_NEAR(color[i], expected, kTolerance)
                    << "roughness " << roughness << " at (" << point.x << ", " << point.y << ") "
                    << toString(color);
            }
        }
    }
}

TEST(EnvironmentLightingTest, WhiteMetalInAUniformEnvironmentReflectsTheBrdfAlbedo)
{
    // 白い金属（F0 = 1）の正面は、環境の明るさ × (A + B)（N·V = 1）になる
    const EnvironmentImage environment = ppa3d::core::makeUniformEnvironment(
        glm::vec3(kFurnaceRadiance));
    constexpr float kTolerance = 0.03F;
    for (const float roughness : {0.3F, 0.8F}) {
        Image actual;
        ASSERT_TRUE(renderSphere(environment,
                                 Surface{.roughness = roughness, .metallic = 1.0F},
                                 0.0F,
                                 actual));
        constexpr float kNearlyFacing = 0.999F;
        const glm::vec2 brdf = referenceBrdf({.nDotV = kNearlyFacing, .roughness = roughness});
        const float expected
            = ppa3d::core::toneMapPbrNeutral(glm::vec3(kFurnaceRadiance * (brdf.x + brdf.y))).r;
        const glm::vec3 center = sphereColor(actual, kSpherePoints.front());
        EXPECT_NEAR(center.r, expected, kTolerance)
            << "roughness " << roughness << " " << toString(center);
    }
}

TEST(EnvironmentLightingTest, BrdfTableMatchesNumericalIntegration)
{
    LogCapture capture;
    std::vector<std::byte> table;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        const auto mesh = MeshRenderer::create(*device,
                                               PPA3D_SHADER_DIR,
                                               ppa3d::core::makeSphereModel());
        {
            // 1 フレーム描くと、前計算が済む
            OffscreenRenderer offscreen(*device, kOffscreen);
            static_cast<void>(offscreen.render(*mesh, kReferenceClearColor, closeCamera()));
        }
        ASSERT_TRUE(mesh->environmentLighting().isPrecomputed());
        constexpr std::size_t kTexelBytes = 4; // R16G16 の浮動小数点
        table = readTexture(*device,
                            mesh->environmentLighting().brdfTable(),
                            static_cast<std::size_t>(ppa3d::render::kBrdfTableSize)
                                * ppa3d::render::kBrdfTableSize * kTexelBytes);
    }
    const std::vector<LogEntry> problems = capture.vulkanProblems();
    ASSERT_TRUE(problems.empty()) << describe(problems);
    ASSERT_FALSE(table.empty());

    constexpr std::uint32_t kSize = ppa3d::render::kBrdfTableSize;
    const auto value_at = [&](std::uint32_t column, std::uint32_t row) {
        std::array<std::uint16_t, 2> halves{};
        const std::size_t offset = ((static_cast<std::size_t>(row) * kSize) + column)
                                   * sizeof(halves);
        const std::span<const std::byte> texel = std::span(table).subspan(offset, sizeof(halves));
        std::memcpy(halves.data(), texel.data(), sizeof(halves));
        const auto [a_bits, b_bits] = halves;
        return glm::vec2(glm::unpackHalf1x16(a_bits), glm::unpackHalf1x16(b_bits));
    };
    // (N·V の列, ラフネスの行)。画素の中心の値で求めている
    constexpr std::array<std::array<std::uint32_t, 2>, 5> kTexels{
        {{63, 63}, {120, 25}, {10, 100}, {127, 127}, {90, 40}}};
    constexpr float kTolerance = 0.02F;
    for (const auto& [column, row] : kTexels) {
        const float n_dot_v = (static_cast<float>(column) + 0.5F) / static_cast<float>(kSize);
        const float roughness = (static_cast<float>(row) + 0.5F) / static_cast<float>(kSize);
        const glm::vec2 expected = referenceBrdf({.nDotV = n_dot_v, .roughness = roughness});
        const glm::vec2 actual = value_at(column, row);
        EXPECT_NEAR(actual.x, expected.x, kTolerance)
            << "A at N.V " << n_dot_v << ", roughness " << roughness;
        EXPECT_NEAR(actual.y, expected.y, kTolerance)
            << "B at N.V " << n_dot_v << ", roughness " << roughness;
    }
}

TEST(EnvironmentLightingTest, RotatingTheEnvironmentMovesTheLitSide)
{
    // 左半分（u < 0.5。−X の側）だけが明るい環境。+Z から見ると、球の左側（−X）が明るい。
    // 環境を半回りさせると、明るい側が +X に移り、球の右側が明るくなる
    constexpr std::uint32_t kWidth = 64;
    constexpr std::uint32_t kHeight = 32;
    constexpr float kBright = 2.0F;
    constexpr float kDark = 0.02F;
    EnvironmentImage environment{.width = kWidth, .height = kHeight, .pixels = {}};
    for (std::uint32_t row = 0; row < kHeight; ++row) {
        for (std::uint32_t column = 0; column < kWidth; ++column) {
            environment.pixels.emplace_back(column < kWidth / 2 ? kBright : kDark);
        }
    }
    const Surface surface{.baseColor = glm::vec3(0.5F), .roughness = 1.0F};
    constexpr SpherePoint kLeft{.x = -0.6F, .y = 0.0F};
    constexpr SpherePoint kRight{.x = 0.6F, .y = 0.0F};
    constexpr float kMargin = 0.1F;

    Image unrotated;
    ASSERT_TRUE(renderSphere(environment, surface, 0.0F, unrotated));
    const glm::vec3 left = sphereColor(unrotated, kLeft);
    const glm::vec3 right = sphereColor(unrotated, kRight);
    EXPECT_GT(left.g, right.g + kMargin)
        << "left " << toString(left) << " right " << toString(right);

    Image rotated;
    ASSERT_TRUE(renderSphere(environment, surface, kPi, rotated));
    const glm::vec3 rotated_left = sphereColor(rotated, kLeft);
    const glm::vec3 rotated_right = sphereColor(rotated, kRight);
    EXPECT_GT(rotated_right.g, rotated_left.g + kMargin)
        << "left " << toString(rotated_left) << " right " << toString(rotated_right);
}

TEST(EnvironmentLightingTest, MeasuresThePrecomputeTime)
{
    // 前計算は最初のフレームで行う。最初のフレームと次のフレームの時間の差を、前計算の時間の目安として出す
    // （提出から GPU の完了まで。時間の上限は決めず、オンボード GPU で確かめた値を ADR-073 に書く）
    LogCapture capture;
    std::string gpu_name;
    double first_ms = 0.0;
    double second_ms = 0.0;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        gpu_name = device->gpu().name;
        const auto mesh = MeshRenderer::create(*device,
                                               PPA3D_SHADER_DIR,
                                               ppa3d::core::makeSphereModel(),
                                               &ppa3d::test::studioEnvironment());
        OffscreenRenderer offscreen(*device, kOffscreen);
        using Clock = std::chrono::steady_clock;
        const auto render_ms = [&] {
            const Clock::time_point start = Clock::now();
            static_cast<void>(offscreen.render(*mesh, kReferenceClearColor, closeCamera()));
            return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        };
        first_ms = render_ms();
        second_ms = render_ms();
    }
    const std::vector<LogEntry> problems = capture.vulkanProblems();
    ASSERT_TRUE(problems.empty()) << describe(problems);
    std::cout << "[ precompute ] " << gpu_name << ": first frame " << first_ms << " ms, next frame "
              << second_ms << " ms, precompute about " << (first_ms - second_ms) << " ms\n";
    RecordProperty("gpu", gpu_name);
    RecordProperty("first_frame_ms", std::to_string(first_ms));
    RecordProperty("next_frame_ms", std::to_string(second_ms));
    EXPECT_GT(first_ms, 0.0);
}
