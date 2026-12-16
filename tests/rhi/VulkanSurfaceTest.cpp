// ウィンドウの surface と swapchain（#23、#24、#25）、三角形の描画（#27）、メッシュの描画（#31）
//   実際の GPU とウィンドウを使うので gpu ラベル（CI では lavapipe で実行する。ADR-031）
//   rhi のテストは Qt を使わないので、Win32 の API で直接ウィンドウを作る

#include "core/Camera.h"
#include "core/Log.h"
#include "core/Primitives.h"
#include "render/MeshRenderer.h"
#include "render/TriangleRenderer.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Convert.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"
#include "rhi/vulkan/Surface.h"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

#include <windows.h>

namespace {

using ppa3d::core::LogSession;
using ppa3d::render::MeshRenderer;
using ppa3d::render::TriangleRenderer;
using ppa3d::rhi::Color;
using ppa3d::rhi::FrameDesc;
using ppa3d::rhi::FrameResult;
using ppa3d::rhi::FrameTiming;
using ppa3d::rhi::InitError;
using ppa3d::rhi::InitErrorCode;
using ppa3d::rhi::SurfaceDesc;
using ppa3d::rhi::vk::Device;
using ppa3d::rhi::vk::DeviceDesc;
using ppa3d::rhi::vk::fromVkFormat;
using ppa3d::rhi::vk::Instance;
using ppa3d::rhi::vk::Surface;
using ppa3d::test::describe;
using ppa3d::test::LogCapture;
using ppa3d::test::LogEntry;

constexpr int kWindowSize = 256;
/// frames-in-flight（2）を何周かさせる
constexpr int kFrameCount = 6;

/// 連続したリサイズで使う大きさ（外枠。縮小・拡大・縦長・横長を混ぜる）
struct WindowSize
{
    int width = 0;
    int height = 0;
};
constexpr std::array<WindowSize, 6> kResizeSteps{{
    {.width = 320, .height = 240},
    {.width = 640, .height = 480},
    {.width = 200, .height = 600},
    {.width = 800, .height = 150},
    {.width = 257, .height = 259},
    {.width = 1024, .height = 768},
}};

/// テスト用の非表示のウィンドウ（RAII）
class TestWindow
{
public:
    TestWindow()
        : m_instance(GetModuleHandleW(nullptr))
        , m_window(createWindow(m_instance))
    {}
    ~TestWindow()
    {
        if (m_window != nullptr) {
            DestroyWindow(m_window);
        }
    }

    TestWindow(const TestWindow&) = delete;
    TestWindow& operator=(const TestWindow&) = delete;
    TestWindow(TestWindow&&) = delete;
    TestWindow& operator=(TestWindow&&) = delete;

    [[nodiscard]] SurfaceDesc desc() const
    {
        return SurfaceDesc{.window = m_window, .instance = m_instance};
    }

    /// 画面に出す（表示のテスト用。フォーカスは奪わない）
    void show() const { ShowWindow(m_window, SW_SHOWNOACTIVATE); }
    void minimize() const { ShowWindow(m_window, SW_SHOWMINNOACTIVE); }
    void restore() const { ShowWindow(m_window, SW_SHOWNOACTIVATE); }

    /// 外枠の大きさを変える（位置とフォーカスはそのまま）
    void resize(WindowSize size) const
    {
        SetWindowPos(m_window,
                     nullptr,
                     0,
                     0,
                     size.width,
                     size.height,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    /// 描画先の大きさ（クライアント領域）
    [[nodiscard]] FrameDesc frame(const Color& color) const
    {
        RECT rect{};
        GetClientRect(m_window, &rect);
        return FrameDesc{.width = static_cast<std::uint32_t>(rect.right - rect.left),
                         .height = static_cast<std::uint32_t>(rect.bottom - rect.top),
                         .clearColor = color,
                         .camera = ppa3d::core::Camera{},
                         .brushCursor = std::nullopt,
                         .stroke = std::nullopt,
                         .displayChannel = std::nullopt,
                         .timingId = std::nullopt};
    }

private:
    static constexpr const wchar_t* kClassName = L"ppa3d_test_window";

    static HWND createWindow(HINSTANCE instance)
    {
        WNDCLASSW window_class{};
        window_class.lpfnWndProc = DefWindowProcW;
        window_class.hInstance = instance;
        window_class.lpszClassName = kClassName;
        RegisterClassW(&window_class); // 2 回目以降は登録済みで失敗するが、そのまま使える
        return CreateWindowExW(0,
                               kClassName,
                               L"ppa3d test",
                               WS_OVERLAPPEDWINDOW,
                               0,
                               0,
                               kWindowSize,
                               kWindowSize,
                               nullptr,
                               nullptr,
                               instance,
                               nullptr);
    }

    HINSTANCE m_instance = nullptr;
    HWND m_window = nullptr;
};

/// count フレーム続けて描き、すべて表示できたか
testing::AssertionResult presentsFrames(Surface& surface, const FrameDesc& frame, int count)
{
    for (int i = 0; i < count; ++i) {
        const FrameResult result = surface.renderFrame(frame);
        if (result != FrameResult::Presented) {
            return testing::AssertionFailure()
                   << "frame " << i << " (" << frame.width << "x" << frame.height
                   << ") was not presented: " << static_cast<int>(result);
        }
    }
    return testing::AssertionSuccess();
}

/// timings が 1 から count までの番号の順で、どれも begin から end までの間に終わっているか
testing::AssertionResult finishedInOrder(const std::vector<FrameTiming>& timings,
                                         std::uint64_t count,
                                         std::chrono::steady_clock::time_point begin,
                                         std::chrono::steady_clock::time_point end)
{
    constexpr std::chrono::milliseconds kTolerance{1}; // GPU と CPU の時計を合わせる誤差
    if (timings.size() != count) {
        return testing::AssertionFailure() << timings.size() << " timings";
    }
    std::uint64_t expected_id = 1;
    for (const FrameTiming& timing : timings) {
        if (timing.id != expected_id || timing.gpuMilliseconds < 0.0
            || timing.gpuFinished < begin - kTolerance || timing.gpuFinished > end + kTolerance) {
            return testing::AssertionFailure()
                   << "unexpected timing " << timing.id << " (expected " << expected_id << "), "
                   << timing.gpuMilliseconds << " ms";
        }
        ++expected_id;
    }
    return testing::AssertionSuccess();
}

/// swapchain が描画先の大きさで作られているか
testing::AssertionResult hasExtentOf(const Surface& surface, const FrameDesc& frame)
{
    const VkExtent2D extent = surface.extent();
    if (extent.width == frame.width && extent.height == frame.height) {
        return testing::AssertionSuccess();
    }
    return testing::AssertionFailure() << "swapchain is " << extent.width << "x" << extent.height
                                       << ", window is " << frame.width << "x" << frame.height;
}

} // namespace

TEST(VulkanSurfaceTest, CreatesSurfaceWithoutValidationMessages)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        const TestWindow window;
        ASSERT_NE(window.desc().window, nullptr);
        {
            const auto surface = Surface::create(*instance, *device, window.desc());
            ASSERT_NE(surface, nullptr);
            EXPECT_NE(surface->handle(), VK_NULL_HANDLE);
        }
        // 作成から破棄までの Validation Layer の警告・エラーがゼロであること
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
}

TEST(VulkanSurfaceTest, FailsWithoutWindow)
{
    LogCapture capture;
    const LogSession session(capture.config());
    const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
    const auto device = Device::create(*instance, DeviceDesc{});
    try {
        static_cast<void>(Surface::create(*instance, *device, SurfaceDesc{}));
        FAIL() << "Surface::create should throw without a window";
    } catch (const InitError& e) {
        EXPECT_EQ(e.code(), InitErrorCode::SurfaceCreateFailed);
    }
}

TEST(VulkanSurfaceTest, RendersFramesWithoutValidationMessages)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        const TestWindow window;
        window.show();
        {
            const auto surface = Surface::create(*instance, *device, window.desc());
            const FrameDesc frame = window.frame(Color{.r = 0.2F, .g = 0.4F, .b = 0.8F});
            for (int i = 0; i < kFrameCount; ++i) {
                EXPECT_EQ(surface->renderFrame(frame), FrameResult::Presented) << "frame " << i;
            }
            EXPECT_NE(surface->format(), VK_FORMAT_UNDEFINED);
            EXPECT_EQ(surface->extent().width, frame.width);
            EXPECT_EQ(surface->extent().height, frame.height);
        }
        // swapchain の作成・描画・表示・破棄までの Validation Layer の警告・エラーがゼロであること
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
}

TEST(VulkanSurfaceTest, MeasuresGpuTimeOfRequestedFrames)
{
    LogCapture capture;
    const LogSession session(capture.config());
    const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
    const auto device = Device::create(*instance,
                                       DeviceDesc{.gpuIndex = std::nullopt, .frameTiming = true});
    if (!device->frameTimingEnabled()) {
        GTEST_SKIP() << "GPU timestamps cannot be calibrated on this driver";
    }
    const TestWindow window;
    window.show();
    {
        const auto surface = Surface::create(*instance, *device, window.desc());
        FrameDesc frame = window.frame(Color{});
        bool presented = presentsFrames(*surface, frame, 1); // 番号の無いフレームは測らない
        const auto begin = std::chrono::steady_clock::now();
        for (std::uint64_t i = 1; i <= kFrameCount; ++i) {
            frame.timingId = i;
            presented = presentsFrames(*surface, frame, 1) && presented;
        }
        EXPECT_TRUE(presented && device->waitIdle());
        const auto end = std::chrono::steady_clock::now();
        EXPECT_TRUE(finishedInOrder(surface->takeFrameTimings(), kFrameCount, begin, end));
        EXPECT_TRUE(surface->takeFrameTimings().empty()); // 同じ結果は 2 回返さない
    }
    const std::vector<LogEntry> problems = capture.vulkanProblems();
    EXPECT_TRUE(problems.empty()) << describe(problems);
}

TEST(VulkanSurfaceTest, SkipsFrameWithZeroSize)
{
    LogCapture capture;
    const LogSession session(capture.config());
    const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
    const auto device = Device::create(*instance, DeviceDesc{});
    const TestWindow window;
    const auto surface = Surface::create(*instance, *device, window.desc());
    EXPECT_EQ(surface->renderFrame(FrameDesc{}), FrameResult::Skipped);
    EXPECT_EQ(surface->format(), VK_FORMAT_UNDEFINED); // swapchain は作らない
}

TEST(VulkanSurfaceTest, RecreatesSwapchainOnResize)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        const TestWindow window;
        window.show();
        {
            const auto surface = Surface::create(*instance, *device, window.desc());
            const Color color{.r = 0.8F, .g = 0.2F, .b = 0.2F};
            ASSERT_TRUE(presentsFrames(*surface, window.frame(color), 1));
            std::uint32_t generation = surface->swapchainGeneration();

            // 描画を挟まずに続けて大きさを変えてから描く（ドラッグ中のリサイズに近い）
            window.resize(kResizeSteps.at(0));
            window.resize(kResizeSteps.at(1));
            for (const WindowSize size : kResizeSteps) {
                window.resize(size);
                const FrameDesc frame = window.frame(color);
                EXPECT_TRUE(presentsFrames(*surface, frame, kFrameCount));
                // swapchain はクライアント領域の大きさで作り直されている
                EXPECT_TRUE(hasExtentOf(*surface, frame));
                EXPECT_GT(surface->swapchainGeneration(), generation);
                generation = surface->swapchainGeneration();
            }
        }
        // 作り直しを繰り返しても、Validation Layer の警告・エラー（破棄漏れを含む）がゼロであること
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
}

TEST(VulkanSurfaceTest, StopsWhileMinimizedAndResumes)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        const TestWindow window;
        window.show();
        {
            const auto surface = Surface::create(*instance, *device, window.desc());
            const FrameDesc frame = window.frame(Color{.g = 0.5F});
            ASSERT_TRUE(presentsFrames(*surface, frame, 1));

            // 最小化中は surface の大きさが 0 になる。Qt のウィジェットは大きさを変えないので、
            // 最小化の前の大きさを渡しても描かないこと
            window.minimize();
            EXPECT_EQ(surface->renderFrame(frame), FrameResult::Skipped);
            EXPECT_EQ(surface->renderFrame(frame), FrameResult::Skipped);

            // 元に戻したら、作り直して描く
            window.restore();
            EXPECT_TRUE(presentsFrames(*surface, frame, kFrameCount));
            EXPECT_TRUE(hasExtentOf(*surface, frame));
        }
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
}

TEST(VulkanSurfaceTest, RendersTriangleWhileResizingAndMinimizing)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        const auto triangle = TriangleRenderer::create(*device, PPA3D_SHADER_DIR);
        const TestWindow window;
        window.show();
        {
            // 三角形（#27）を描く。surface は renderer より先に破棄する
            const auto surface = Surface::create(*instance, *device, window.desc(), triangle.get());
            const Color color{.r = 0.0242F, .g = 0.0242F, .b = 0.0242F};
            ASSERT_TRUE(presentsFrames(*surface, window.frame(color), kFrameCount));
            // pipeline は swapchain の形式で作られている
            EXPECT_EQ(triangle->formats().color, fromVkFormat(surface->format()));
            EXPECT_EQ(triangle->formats().depth, fromVkFormat(device->depthFormat()));

            for (const WindowSize size : kResizeSteps) {
                window.resize(size);
                EXPECT_TRUE(presentsFrames(*surface, window.frame(color), kFrameCount));
            }
            window.minimize();
            EXPECT_EQ(surface->renderFrame(window.frame(color)), FrameResult::Skipped);
            window.restore();
            EXPECT_TRUE(presentsFrames(*surface, window.frame(color), kFrameCount));
        }
        // pipeline の作成・描画・作り直し・破棄までの Validation Layer の警告・エラーがゼロであること
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
}

TEST(VulkanSurfaceTest, RendersMeshWhileResizingAndMinimizing)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        // 立方体（#31）を、フレームごとの UBO と深度テストで描く
        const auto mesh = MeshRenderer::create(*device,
                                               PPA3D_SHADER_DIR,
                                               ppa3d::core::makeCubeModel());
        const TestWindow window;
        window.show();
        {
            // surface は renderer より先に破棄する
            const auto surface = Surface::create(*instance, *device, window.desc(), mesh.get());
            const Color color{.r = 0.0242F, .g = 0.0242F, .b = 0.0242F};
            ASSERT_TRUE(presentsFrames(*surface, window.frame(color), kFrameCount));
            // 縦横比が変わっても描ける（UBO はフレームごとに書き直す）
            for (const WindowSize size : kResizeSteps) {
                window.resize(size);
                EXPECT_TRUE(presentsFrames(*surface, window.frame(color), kFrameCount));
            }
            window.minimize();
            EXPECT_EQ(surface->renderFrame(window.frame(color)), FrameResult::Skipped);
            window.restore();
            EXPECT_TRUE(presentsFrames(*surface, window.frame(color), kFrameCount));
        }
        // バッファ・descriptor・pipeline の作成から描画・破棄までの Validation Layer の警告・エラーがゼロであること
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
}
