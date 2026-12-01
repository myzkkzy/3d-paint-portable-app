#pragma once

// ウィンドウの Vulkan surface と swapchain、フレームの同期（#23、#24）

#include "rhi/Surface.h"
#include "rhi/vulkan/InitError.h"

#include <volk.h>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace p3d::rhi::vk {

class Device;
class Instance;

/// 同時に GPU で処理するフレームの数（frames-in-flight）
inline constexpr std::uint32_t kFramesInFlight = 2;

/// VkSurfaceKHR と swapchain、フレームごとの command buffer・semaphore・fence を持つ（RAII）。
/// Device より先に破棄し、作ったウィンドウより先に破棄すること
class Surface final : public rhi::Surface
{
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// ウィンドウ（desc）の surface を作り、device の queue で表示できることを確かめる。
    /// swapchain は最初の renderFrame で作る（その時点のウィンドウの大きさで作るため）。
    /// 失敗したら InitError（SurfaceCreateFailed）を投げる
    [[nodiscard]] static std::unique_ptr<Surface> create(const Instance& instance,
                                                         const Device& device,
                                                         const rhi::SurfaceDesc& desc);

    explicit Surface(Key /*key*/) {}
    ~Surface() override;

    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;
    Surface(Surface&&) = delete;
    Surface& operator=(Surface&&) = delete;

    [[nodiscard]] rhi::FrameResult renderFrame(const rhi::FrameDesc& frame) override;

    [[nodiscard]] VkSurfaceKHR handle() const noexcept { return m_surface; }
    /// swapchain の形式（まだ作っていなければ VK_FORMAT_UNDEFINED）
    [[nodiscard]] VkFormat format() const noexcept { return m_format; }
    /// swapchain の大きさ（まだ作っていなければ 0×0）
    [[nodiscard]] VkExtent2D extent() const noexcept { return m_extent; }

private:
    /// 1 フレーム分の記録・同期のオブジェクト
    struct Frame
    {
        VkCommandPool commandPool = VK_NULL_HANDLE;
        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
        /// swapchain の画像を取得したら signal される
        VkSemaphore imageAvailable = VK_NULL_HANDLE;
        /// このフレームの GPU の処理が終わったら signal される（作成時は signal 済み）
        VkFence inFlight = VK_NULL_HANDLE;
    };

    enum class SwapchainStatus : std::uint8_t {
        Ready,
        ZeroSize, ///< ウィンドウの大きさが 0（最小化中など）なので作らなかった
        Failed,
    };

    void createFrames();
    [[nodiscard]] SwapchainStatus createSwapchain(const rhi::FrameDesc& frame);
    void destroySwapchain() noexcept;
    void recordClear(VkCommandBuffer command_buffer,
                     std::uint32_t image_index,
                     const rhi::Color& color) const;

    const Device* m_device = nullptr;
    VkInstance m_instance = VK_NULL_HANDLE;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;

    VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
    VkFormat m_format = VK_FORMAT_UNDEFINED;
    VkExtent2D m_extent{};
    std::vector<VkImage> m_images;
    std::vector<VkImageView> m_imageViews;
    /// 描画が終わったら signal され、表示がそれを待つ。表示の完了は fence で分からないため、
    /// フレームごとではなく swapchain の画像ごとに持つ（同じ画像をもう一度取得できた時点で、前の表示は終わっている）
    std::vector<VkSemaphore> m_renderFinished;
    /// ウィンドウの大きさが変わり、swapchain を作り直す必要がある（作り直しは #25）
    bool m_outOfDate = false;

    std::array<Frame, kFramesInFlight> m_frames{};
    std::uint32_t m_frameIndex = 0;
};

} // namespace p3d::rhi::vk
