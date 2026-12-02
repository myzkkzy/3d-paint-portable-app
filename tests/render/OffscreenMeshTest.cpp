// オフスクリーンに描いた立方体を基準画像と比べる（#31、ADR-025）。
//   カメラの行列（UBO と descriptor）・頂点とインデックスのバッファ・深度テスト・背面カリングを
//   まとめて確かめる。実際の GPU を使うので gpu ラベル（CI では実行しない）。
//   基準画像の作り直しは render/ReferenceImage.h
//
//   正しく描けていれば、斜め上から見た立方体の 3 面（+X 赤・+Y 緑・+Z 青）だけが見える。
//   カリングや投影の向きを間違えると、奥の面（水色・紫・黄）が見えたり、上下が逆になったりする

#include "core/Camera.h"
#include "core/Log.h"
#include "render/Image.h"
#include "render/OffscreenRenderer.h"
#include "render/ReferenceImage.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"
#include "rhi/vulkan/MeshRenderer.h"
#include "rhi/vulkan/Uploader.h"

#include <gtest/gtest.h>

#include <glm/vec3.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace {

using ppa3d::core::Camera;
using ppa3d::core::LogSession;
using ppa3d::rhi::vk::Device;
using ppa3d::rhi::vk::DeviceDesc;
using ppa3d::rhi::vk::Instance;
using ppa3d::rhi::vk::MeshRenderer;
using ppa3d::rhi::vk::Uploader;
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
        std::optional<Uploader> uploader = Uploader::create(*device);
        if (!uploader) {
            FAIL() << "Uploader::create failed";
        }
        const auto mesh = MeshRenderer::create(*device,
                                               *uploader,
                                               PPA3D_SHADER_DIR,
                                               ppa3d::rhi::vk::coloredCube());
        mesh->setCamera(obliqueCamera());
        {
            // 描画先は renderer より先に破棄する（どちらも device より先）
            OffscreenRenderer offscreen(*device, kOffscreen);
            actual = offscreen.render(*mesh, kReferenceClearColor);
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
