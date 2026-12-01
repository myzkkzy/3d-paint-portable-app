// ウィンドウの surface と swapchain（#23、#24）。実際の GPU とウィンドウを使うので gpu ラベル（CI では実行しない）
//   rhi のテストは Qt を使わないので、Win32 の API で直接ウィンドウを作る

#include "core/Log.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"
#include "rhi/vulkan/Surface.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include <windows.h>

namespace {

using p3d::core::LogSession;
using p3d::rhi::Color;
using p3d::rhi::FrameDesc;
using p3d::rhi::FrameResult;
using p3d::rhi::SurfaceDesc;
using p3d::rhi::vk::Device;
using p3d::rhi::vk::DeviceDesc;
using p3d::rhi::vk::InitError;
using p3d::rhi::vk::InitErrorCode;
using p3d::rhi::vk::Instance;
using p3d::rhi::vk::Surface;
using p3d::test::describe;
using p3d::test::LogCapture;
using p3d::test::LogEntry;

constexpr int kWindowSize = 256;
/// frames-in-flight（2）を何周かさせる
constexpr int kFrameCount = 6;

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

    /// 描画先の大きさ（クライアント領域）
    [[nodiscard]] FrameDesc frame(const Color& color) const
    {
        RECT rect{};
        GetClientRect(m_window, &rect);
        return FrameDesc{.width = static_cast<std::uint32_t>(rect.right - rect.left),
                         .height = static_cast<std::uint32_t>(rect.bottom - rect.top),
                         .clearColor = color};
    }

private:
    static constexpr const wchar_t* kClassName = L"p3d_test_window";

    static HWND createWindow(HINSTANCE instance)
    {
        WNDCLASSW window_class{};
        window_class.lpfnWndProc = DefWindowProcW;
        window_class.hInstance = instance;
        window_class.lpszClassName = kClassName;
        RegisterClassW(&window_class); // 2 回目以降は登録済みで失敗するが、そのまま使える
        return CreateWindowExW(0,
                               kClassName,
                               L"p3d test",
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

} // namespace

TEST(VulkanSurfaceTest, CreatesSurfaceWithoutValidationMessages)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(p3d::test::testInstanceDesc(true));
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
    const auto instance = Instance::create(p3d::test::testInstanceDesc(true));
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
        const auto instance = Instance::create(p3d::test::testInstanceDesc(true));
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

TEST(VulkanSurfaceTest, SkipsFrameWithZeroSize)
{
    LogCapture capture;
    const LogSession session(capture.config());
    const auto instance = Instance::create(p3d::test::testInstanceDesc(true));
    const auto device = Device::create(*instance, DeviceDesc{});
    const TestWindow window;
    const auto surface = Surface::create(*instance, *device, window.desc());
    EXPECT_EQ(surface->renderFrame(FrameDesc{}), FrameResult::Skipped);
    EXPECT_EQ(surface->format(), VK_FORMAT_UNDEFINED); // swapchain は作らない
}
