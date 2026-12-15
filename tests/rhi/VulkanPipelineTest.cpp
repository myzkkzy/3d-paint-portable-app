// シェーダーの読み込みとパイプライン（#27）。実際の GPU を使うので gpu ラベル（CI では lavapipe で実行する。ADR-031）

#include "core/Log.h"
#include "render/TriangleRenderer.h"
#include "rhi/FrameRecorder.h"
#include "rhi/InitError.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Convert.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"
#include "rhi/vulkan/ShaderModule.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace {

using ppa3d::core::LogSession;
using ppa3d::render::TriangleRenderer;
using ppa3d::rhi::Format;
using ppa3d::rhi::InitError;
using ppa3d::rhi::InitErrorCode;
using ppa3d::rhi::RenderTargetFormats;
using ppa3d::rhi::vk::Device;
using ppa3d::rhi::vk::DeviceDesc;
using ppa3d::rhi::vk::fromVkFormat;
using ppa3d::rhi::vk::Instance;
using ppa3d::rhi::vk::ShaderModule;
using ppa3d::test::describe;
using ppa3d::test::LogCapture;
using ppa3d::test::LogEntry;

/// テストで作るファイルの置き場所（RAII。終わったら消す）
/// 今のテストの名前（スイート名.テスト名。/ は _ にする）。一時フォルダの名前に使い、
/// ctest が並列に実行しても、ほかのテストのフォルダとぶつからないようにする
std::string currentTestName()
{
    const ::testing::TestInfo* info = ::testing::UnitTest::GetInstance()->current_test_info();
    std::string name = std::string(info->test_suite_name()) + "." + info->name();
    std::ranges::replace(name, '/', '_');
    return name;
}

class TempDir
{
public:
    TempDir()
        : m_path(std::filesystem::temp_directory_path()
                 / ("ppa3d-pipeline-test-" + currentTestName()))
    {
        std::filesystem::remove_all(m_path);
        std::filesystem::create_directories(m_path);
    }
    ~TempDir()
    {
        try {
            std::error_code ignored;
            std::filesystem::remove_all(m_path, ignored);
            // NOLINTNEXTLINE(bugprone-empty-catch): デストラクタから例外を出さない。消せなくてもテストは続ける
        } catch (...) {
        }
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    TempDir(TempDir&&) = delete;
    TempDir& operator=(TempDir&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return m_path; }

private:
    std::filesystem::path m_path;
};

/// action が InitError（ShaderLoadFailed）を投げるか
template<class Action>
testing::AssertionResult throwsShaderLoadFailed(Action action)
{
    try {
        action();
    } catch (const InitError& e) {
        if (e.code() == InitErrorCode::ShaderLoadFailed) {
            return testing::AssertionSuccess();
        }
        return testing::AssertionFailure() << "unexpected InitError: " << e.what();
    }
    return testing::AssertionFailure() << "no exception was thrown";
}

} // namespace

TEST(VulkanPipelineTest, LoadsBuiltShaders)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        const std::filesystem::path dir{PPA3D_SHADER_DIR};
        {
            const ShaderModule vertex = ShaderModule::load(*device, dir / "triangle.vert.spv");
            const ShaderModule fragment = ShaderModule::load(*device, dir / "triangle.frag.spv");
            EXPECT_NE(vertex.handle(), VK_NULL_HANDLE);
            EXPECT_NE(fragment.handle(), VK_NULL_HANDLE);
        }
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
}

// どの言語の Windows でも、その文字コードで表せない文字を含むフォルダに置けること（#88）
TEST(VulkanPipelineTest, LoadsShadersFromUnicodeFolder)
{
    LogCapture capture;
    const LogSession session(capture.config());
    const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
    const auto device = Device::create(*instance, DeviceDesc{});
    const TempDir dir;
    const std::filesystem::path shaders = dir.path() / std::filesystem::path(u8"日本語 한글");
    std::filesystem::copy(std::filesystem::path{PPA3D_SHADER_DIR}, shaders);

    EXPECT_NE(TriangleRenderer::create(*device, shaders), nullptr);
    // 失敗の知らせにもパスを入れる
    EXPECT_TRUE(throwsShaderLoadFailed(
        [&] { static_cast<void>(TriangleRenderer::create(*device, shaders / "missing")); }));
}

TEST(VulkanPipelineTest, FailsOnMissingOrBrokenShader)
{
    LogCapture capture;
    const LogSession session(capture.config());
    const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
    const auto device = Device::create(*instance, DeviceDesc{});
    const TempDir dir;

    // ファイルが無い
    EXPECT_TRUE(throwsShaderLoadFailed(
        [&] { static_cast<void>(ShaderModule::load(*device, dir.path() / "missing.spv")); }));

    // SPIR-V ではない（4 の倍数の大きさだが、先頭がマジックナンバーでない）
    const std::filesystem::path broken = dir.path() / "broken.spv";
    std::ofstream(broken, std::ios::binary) << "not a shader";
    EXPECT_TRUE(
        throwsShaderLoadFailed([&] { static_cast<void>(ShaderModule::load(*device, broken)); }));

    // 空のファイル
    const std::filesystem::path empty = dir.path() / "empty.spv";
    std::ofstream(empty, std::ios::binary).flush();
    EXPECT_TRUE(
        throwsShaderLoadFailed([&] { static_cast<void>(ShaderModule::load(*device, empty)); }));

    // シェーダーの置き場所が違う（app は起動時にこれを受けてエラーを表示する）
    EXPECT_TRUE(throwsShaderLoadFailed(
        [&] { static_cast<void>(TriangleRenderer::create(*device, dir.path())); }));
}

TEST(VulkanPipelineTest, CreatesTrianglePipelineForEachFormat)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        {
            const auto triangle = TriangleRenderer::create(*device, PPA3D_SHADER_DIR);
            // pipeline は prepare で作る
            EXPECT_EQ(triangle->formats(), RenderTargetFormats{});

            const RenderTargetFormats bgra{.color = Format::B8G8R8A8Srgb,
                                           .depth = fromVkFormat(device->depthFormat())};
            ASSERT_TRUE(triangle->prepare(bgra));
            EXPECT_EQ(triangle->formats(), bgra);
            ASSERT_TRUE(triangle->prepare(bgra)); // 同じ形式なら作り直さない

            // 形式が変わったら作り直す（swapchain の形式は GPU やモニターで変わりうる）
            const RenderTargetFormats rgba{.color = Format::R8G8B8A8Srgb,
                                           .depth = fromVkFormat(device->depthFormat())};
            ASSERT_TRUE(triangle->prepare(rgba));
            EXPECT_EQ(triangle->formats(), rgba);
        }
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
        EXPECT_EQ(capture.find("Pipeline created: Triangle pipeline").size(), 2U);
    }
}
