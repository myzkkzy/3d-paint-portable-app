// オフスクリーンに描いた三角形を基準画像と比べる（#28、ADR-021）。
// 実際の GPU を使うので gpu ラベル（CI では lavapipe で実行する。ADR-031）。基準画像の作り直しは render/ReferenceImage.h

#include "core/Log.h"
#include "render/Image.h"
#include "render/OffscreenRenderer.h"
#include "render/ReferenceImage.h"
#include "render/TriangleRenderer.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

namespace {

using ppa3d::core::LogSession;
using ppa3d::render::TriangleRenderer;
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
            actual = offscreen.render(*triangle, kReferenceClearColor);
        }
        // 描画先・pipeline の作成から破棄まで、Validation Layer の警告・エラーがゼロであること
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
    ASSERT_EQ(actual.width, OffscreenDesc{}.width);
    ASSERT_EQ(actual.height, OffscreenDesc{}.height);

    if (updateReferenceImagesRequested()) {
        const std::filesystem::path reference = referenceImagePath("triangle");
        ASSERT_TRUE(savePng(reference, actual)) << "cannot write " << reference.string();
        GTEST_SKIP() << "Updated the reference image with " << gpu_name << ": "
                     << reference.string();
    }
    EXPECT_TRUE(matchesReference("triangle", actual, gpu_name));
}
