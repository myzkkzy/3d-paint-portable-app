// オフスクリーンに描いた三角形を基準画像と比べる（#28、ADR-021）。
// 実際の GPU を使うので gpu ラベル（CI では実行しない）
//
// 基準画像の作り直し：描画を意図して変えたときは、環境変数 PPA3D_UPDATE_REFERENCE_IMAGES=1 を付けて
// 実行すると、比べずに基準画像（assets/test/render/）を書き出す。書き出した画像は目で確かめてからコミットする。

#include "core/Log.h"
#include "render/Image.h"
#include "render/OffscreenRenderer.h"
#include "rhi/Surface.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"
#include "rhi/vulkan/TriangleRenderer.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using ppa3d::core::LogSession;
using ppa3d::rhi::Color;
using ppa3d::rhi::vk::Device;
using ppa3d::rhi::vk::DeviceDesc;
using ppa3d::rhi::vk::Instance;
using ppa3d::rhi::vk::TriangleRenderer;
using ppa3d::test::compareImages;
using ppa3d::test::describe;
using ppa3d::test::Image;
using ppa3d::test::ImageComparison;
using ppa3d::test::ImageTolerance;
using ppa3d::test::loadPng;
using ppa3d::test::LogCapture;
using ppa3d::test::LogEntry;
using ppa3d::test::OffscreenDesc;
using ppa3d::test::OffscreenRenderer;
using ppa3d::test::savePng;

/// 背景の色（リニア）。アプリのビューポートと同じ暗い灰色（sRGB で 43 前後）
constexpr Color kClearColor{.r = 0.0242F, .g = 0.0242F, .b = 0.0242F};

/// 許容誤差（ADR-021）。GPU によって色の補間の丸めや縁のラスタライズがわずかに違う。
/// Intel UHD Graphics 730 で作った基準画像と RTX 3060 の差は、1 チャンネル最大 1・違う画素 0 だった。
/// 色は 2 まで同じとみなし、縁の違いに備えて違う画素は 0.1%（256×256 で 65 画素）まで許す
constexpr ImageTolerance kTolerance{.channel = 2, .mismatchRatio = 0.001};

constexpr std::string_view kUpdateVariable = "PPA3D_UPDATE_REFERENCE_IMAGES";

/// 環境変数が "1" か
bool environmentFlag(std::string_view name)
{
    const std::string terminated(name);
#ifdef _MSC_VER
    // MSVC では std::getenv が非推奨の警告（C4996）になるので _dupenv_s を使う
    char* value = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&value, &size, terminated.c_str()) != 0 || value == nullptr) {
        return false;
    }
    const std::string text(value);
    std::free(value); // NOLINT(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory)
    return text == "1";
#else
    const char* value = std::getenv(terminated.c_str()); // NOLINT(concurrency-mt-unsafe)
    return value != nullptr && std::string_view(value) == "1";
#endif
}

std::filesystem::path referenceImage(std::string_view name)
{
    std::filesystem::path path = std::filesystem::path(PPA3D_TEST_ASSET_DIR) / "render"
                                 / (std::string(name) + ".png");
    return path.make_preferred(); // メッセージに出すので区切り文字をそろえる
}

std::filesystem::path outputImage(std::string_view name)
{
    std::filesystem::path path = std::filesystem::path(PPA3D_TEST_OUTPUT_DIR) / "render"
                                 / (std::string(name) + ".png");
    return path.make_preferred();
}

/// actual を基準画像 name と比べる。一致しなければ実際の画像と差分画像を書き出す
testing::AssertionResult matchesReference(std::string_view name,
                                          const Image& actual,
                                          std::string_view gpu_name)
{
    const std::filesystem::path reference = referenceImage(name);
    const std::optional<Image> expected = loadPng(reference);
    if (!expected) {
        return testing::AssertionFailure()
               << "cannot read the reference image " << reference.string() << " (run with "
               << kUpdateVariable << "=1 to create it, or check that Git LFS fetched it)";
    }
    const ImageComparison comparison = compareImages(*expected, actual, kTolerance);
    // 許容誤差を決める・見直すときのために、一致したときも差を出しておく
    std::cout << "[ compare  ] " << name << " on " << gpu_name << ": " << comparison.summary()
              << '\n';
    if (comparison.matches) {
        return testing::AssertionSuccess();
    }
    const std::filesystem::path actual_path = outputImage(std::string(name) + "-actual");
    const std::filesystem::path diff_path = outputImage(std::string(name) + "-diff");
    const bool saved = savePng(actual_path, actual)
                       && (comparison.diff.rgba.empty() || savePng(diff_path, comparison.diff));
    auto failure = testing::AssertionFailure();
    failure << name << " differs from the reference on " << gpu_name << ": " << comparison.summary()
            << " (tolerance: channel " << kTolerance.channel << ", ratio "
            << kTolerance.mismatchRatio << ")";
    if (saved) {
        failure << "\n  actual: " << actual_path.string() << "\n  diff:   " << diff_path.string();
    }
    return failure;
}

} // namespace

TEST(OffscreenTriangleTest, MatchesReferenceImage)
{
    LogCapture capture;
    Image actual;
    std::string gpu_name;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        gpu_name = device->gpu().name;
        const auto triangle = TriangleRenderer::create(*device, PPA3D_SHADER_DIR);
        {
            // 描画先は renderer より先に破棄する（どちらも device より先）
            OffscreenRenderer offscreen(*device, OffscreenDesc{});
            actual = offscreen.render(*triangle, kClearColor);
        }
        // 描画先・pipeline の作成から破棄まで、Validation Layer の警告・エラーがゼロであること
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
    ASSERT_EQ(actual.width, OffscreenDesc{}.width);
    ASSERT_EQ(actual.height, OffscreenDesc{}.height);

    if (environmentFlag(kUpdateVariable)) {
        const std::filesystem::path reference = referenceImage("triangle");
        ASSERT_TRUE(savePng(reference, actual)) << "cannot write " << reference.string();
        GTEST_SKIP() << "Updated the reference image with " << gpu_name << ": "
                     << reference.string();
    }
    EXPECT_TRUE(matchesReference("triangle", actual, gpu_name));
}
