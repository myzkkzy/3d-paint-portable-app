#pragma once

// ウィンドウの Vulkan surface と swapchain、フレームの同期（#23、#24、#25）
//   描く中身は rhi::FrameRecorder に任せる（#27、ADR-019、ADR-030）

#include "rhi/FrameRecorder.h"
#include "rhi/InitError.h"
#include "rhi/Surface.h"
#include "rhi/Types.h"
#include "rhi/vulkan/DepthBuffer.h"
#include "rhi/vulkan/FrameTimer.h"

#include <volk.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace ppa3d::rhi::vk {

class Device;
class Instance;

/// 同時に GPU で処理するフレームの数（frames-in-flight。rhi/Types.h で定義する）
using rhi::kFramesInFlight;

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
    /// recorder はクリアの後に描く中身（無ければクリアだけ）。所有しないので、この Surface より長く生かすこと。
    /// 失敗したら InitError（SurfaceCreateFailed）を投げる
    [[nodiscard]] static std::unique_ptr<Surface> create(const Instance& instance,
                                                         const Device& device,
                                                         const rhi::SurfaceDesc& desc,
                                                         rhi::FrameRecorder* recorder = nullptr);

    explicit Surface(Key /*key*/) {}
    ~Surface() override;

    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;
    Surface(Surface&&) = delete;
    Surface& operator=(Surface&&) = delete;

    [[nodiscard]] rhi::FrameResult renderFrame(const rhi::FrameDesc& frame) override;
    [[nodiscard]] std::vector<rhi::FrameTiming> takeFrameTimings() override;

    [[nodiscard]] VkSurfaceKHR handle() const noexcept { return m_surface; }
    /// swapchain の形式（まだ作っていなければ VK_FORMAT_UNDEFINED）
    [[nodiscard]] VkFormat format() const noexcept { return m_format; }
    /// swapchain の大きさ（まだ作っていなければ 0×0）
    [[nodiscard]] VkExtent2D extent() const noexcept { return m_extent; }
    /// swapchain を作った回数（作り直しの確認用）
    [[nodiscard]] std::uint32_t swapchainGeneration() const noexcept { return m_generation; }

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
    /// frame_index のフレームの計測の結果を m_timings に移す。fence の完了を確かめてから呼ぶ
    void collectTiming(std::uint32_t frame_index);
    /// 今の swapchain を破棄して作り直す（無ければ作る）。大きさが 0 なら作らずに ZeroSize。
    /// 作れたら recorder を新しい形式に合わせる
    [[nodiscard]] SwapchainStatus recreateSwapchain(const rhi::FrameDesc& frame);
    [[nodiscard]] SwapchainStatus createSwapchain(const rhi::FrameDesc& frame,
                                                  VkSwapchainKHR old_swapchain);
    void destroySwapchain() noexcept;
    /// 1 フレーム描く。swapchain が古ければ先に作り直す
    [[nodiscard]] rhi::FrameResult renderOnce(const rhi::FrameDesc& frame);
    /// 画像を取得した後に描けなかったときの後始末。取得の semaphore を空の送信で消費して fence を
    /// signal させ、取得したままの画像は swapchain の作り直しで手放す
    [[nodiscard]] rhi::FrameResult abandonFrame(const Frame& frame, bool fence_reset);
    /// 色と深度をクリアして recorder の中身を描き、表示用のレイアウトに移す
    void recordFrame(VkCommandBuffer command_buffer,
                     std::uint32_t image_index,
                     const rhi::FrameDesc& frame);

    const Device* m_device = nullptr;
    rhi::FrameRecorder* m_recorder = nullptr;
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
    /// swapchain と同じ大きさの深度バッファ（#30）。swapchain と一緒に作り直す。
    /// 1 枚を frames-in-flight のフレームで使い回す（記録の最初のバリアで前のフレームの書き込みを待つ）
    std::optional<DepthBuffer> m_depth;
    /// swapchain を作ったときに求められた大きさ（FrameDesc）。変わったら作り直す
    VkExtent2D m_requestedExtent{};
    std::uint32_t m_generation = 0;
    /// OUT_OF_DATE / SUBOPTIMAL を受けたなど、次のフレームの前に swapchain を作り直す
    bool m_needsRecreate = false;
    /// 後始末もできないほど GPU が使えなくなった（device lost など）。以降は描かない
    bool m_broken = false;

    std::array<Frame, kFramesInFlight> m_frames{};
    std::uint32_t m_frameIndex = 0;

    /// GPU の処理の計測（#87）。有効にしていなければ空
    std::unique_ptr<FrameTimer> m_timer;
    /// まだ受け取られていない計測の結果
    std::vector<rhi::FrameTiming> m_timings;
};

} // namespace ppa3d::rhi::vk
