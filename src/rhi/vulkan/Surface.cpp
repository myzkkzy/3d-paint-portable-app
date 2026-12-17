#include "rhi/vulkan/Surface.h"

#include "core/Log.h"
#include "rhi/FrameRecorder.h"
#include "rhi/vulkan/CommandList.h"
#include "rhi/vulkan/Convert.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/FrameTimer.h"
#include "rhi/vulkan/Instance.h"
#include "rhi/vulkan/SwapchainConfig.h"

#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

/// GPU の処理や画像の取得を待つ上限（無制限）
constexpr std::uint64_t kNoTimeout = std::numeric_limits<std::uint64_t>::max();

/// Vulkan の呼び出しが失敗したらログに出す（フレーム中の失敗は戻り値で返すため）
bool succeeded(VkResult result, std::string_view what)
{
    if (result == VK_SUCCESS) {
        return true;
    }
    log::error(kLogCategory, "{} failed (VkResult {})", what, static_cast<int>(result));
    return false;
}

/// 初期化中の Vulkan の呼び出しが失敗したら InitError を投げる
void require(VkResult result, std::string_view what)
{
    if (result != VK_SUCCESS) {
        throw InitError(InitErrorCode::SurfaceCreateFailed,
                        std::format("{} failed (VkResult {})", what, static_cast<int>(result)));
    }
}

VkSemaphore createSemaphore(VkDevice device)
{
    VkSemaphoreCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkSemaphore semaphore = VK_NULL_HANDLE;
    if (vkCreateSemaphore(device, &create_info, nullptr, &semaphore) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return semaphore;
}

/// 色の画像全体（mip 1 段、レイヤー 1 枚）の barrier（synchronization2）。レイアウトと段階は呼び出し側で決める
VkImageMemoryBarrier2 colorImageBarrier(VkImage image)
{
    VkImageMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.layerCount = 1;
    return barrier;
}

void pipelineBarrier(VkCommandBuffer command_buffer, const VkImageMemoryBarrier2& barrier)
{
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(command_buffer, &dependency);
}

} // namespace

std::unique_ptr<Surface> Surface::create(const Instance& instance,
                                         const Device& device,
                                         const rhi::SurfaceDesc& desc,
                                         rhi::FrameRecorder* recorder)
{
    if (desc.window == nullptr) {
        throw InitError(InitErrorCode::SurfaceCreateFailed, "No native window for the surface");
    }

    // ここから先で例外が出ても、作ったものはデストラクタで破棄される
    auto surface = std::make_unique<Surface>(Key{});
    surface->m_device = &device;
    surface->m_recorder = recorder;
    surface->m_instance = instance.handle();

#ifdef VK_USE_PLATFORM_WIN32_KHR
    VkWin32SurfaceCreateInfoKHR create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    create_info.hinstance = static_cast<HINSTANCE>(desc.instance);
    create_info.hwnd = static_cast<HWND>(desc.window);
    const VkResult result = vkCreateWin32SurfaceKHR(instance.handle(),
                                                    &create_info,
                                                    nullptr,
                                                    &surface->m_surface);
#else
    const VkResult result = VK_ERROR_EXTENSION_NOT_PRESENT; // Windows 以外は未対応（ADR-004）
#endif
    if (result != VK_SUCCESS) {
        surface->m_surface = VK_NULL_HANDLE;
        throw InitError(InitErrorCode::SurfaceCreateFailed,
                        std::format("Failed to create the window surface (VkResult {})",
                                    static_cast<int>(result)));
    }

    // GPU の選択では Win32 の表示対応を確かめたが、実際のウィンドウでも表示できるかを確かめる
    VkBool32 supported = VK_FALSE;
    if (vkGetPhysicalDeviceSurfaceSupportKHR(device.physicalDevice(),
                                             device.queueFamily(),
                                             surface->m_surface,
                                             &supported)
            != VK_SUCCESS
        || supported != VK_TRUE) {
        throw InitError(InitErrorCode::SurfaceCreateFailed,
                        std::format("{} cannot present to this window (queue family {})",
                                    device.gpu().name,
                                    device.queueFamily()));
    }

    device.setObjectName(VK_OBJECT_TYPE_SURFACE_KHR, surface->m_surface, "Viewport surface");
    surface->createFrames();
    surface->m_timer = FrameTimer::create(device);
    log::debug(kLogCategory, "Window surface created");
    return surface;
}

Surface::~Surface()
{
    if (m_device != nullptr) {
        // GPU がまだ使っているかもしれないので、処理の完了を待ってから破棄する
        static_cast<void>(vkDeviceWaitIdle(m_device->handle()));
        const VkDevice device = m_device->handle();
        m_timer.reset();
        for (Frame& frame : m_frames) {
            vkDestroyFence(device, frame.inFlight, nullptr);
            vkDestroySemaphore(device, frame.imageAvailable, nullptr);
            vkDestroyCommandPool(device, frame.commandPool, nullptr); // command buffer も解放される
        }
        destroySwapchain();
    }
    // swapchain より後に surface を破棄する
    if (m_surface != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(m_instance, m_surface, nullptr);
        try {
            log::debug(kLogCategory, "Window surface destroyed");
            // NOLINTNEXTLINE(bugprone-empty-catch): デストラクタから例外を出さない。ログが無くても破棄は済んでいる
        } catch (...) {
        }
    }
}

void Surface::createFrames()
{
    const VkDevice device = m_device->handle();
    for (std::uint32_t i = 0; i < kFramesInFlight; ++i) {
        Frame& frame = m_frames.at(i);

        VkCommandPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool_info.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT; // 毎フレーム記録し直す
        pool_info.queueFamilyIndex = m_device->queueFamily();
        require(vkCreateCommandPool(device, &pool_info, nullptr, &frame.commandPool),
                "vkCreateCommandPool");

        VkCommandBufferAllocateInfo allocate_info{};
        allocate_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocate_info.commandPool = frame.commandPool;
        allocate_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate_info.commandBufferCount = 1;
        require(vkAllocateCommandBuffers(device, &allocate_info, &frame.commandBuffer),
                "vkAllocateCommandBuffers");

        frame.imageAvailable = createSemaphore(device);
        if (frame.imageAvailable == VK_NULL_HANDLE) {
            require(VK_ERROR_INITIALIZATION_FAILED, "vkCreateSemaphore");
        }

        // 最初のフレームで待たずに済むよう、signal 済みで作る
        VkFenceCreateInfo fence_info{};
        fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        require(vkCreateFence(device, &fence_info, nullptr, &frame.inFlight), "vkCreateFence");

        m_device->setObjectName(VK_OBJECT_TYPE_COMMAND_POOL,
                                frame.commandPool,
                                std::format("Frame {} command pool", i));
        m_device->setObjectName(VK_OBJECT_TYPE_COMMAND_BUFFER,
                                frame.commandBuffer,
                                std::format("Frame {} command buffer", i));
        m_device->setObjectName(VK_OBJECT_TYPE_SEMAPHORE,
                                frame.imageAvailable,
                                std::format("Frame {} image available", i));
        m_device->setObjectName(VK_OBJECT_TYPE_FENCE,
                                frame.inFlight,
                                std::format("Frame {} in flight", i));
    }
}

Surface::SwapchainStatus Surface::createSwapchain(const rhi::FrameDesc& frame,
                                                  VkSwapchainKHR old_swapchain)
{
    const VkPhysicalDevice physical_device = m_device->physicalDevice();
    const VkDevice device = m_device->handle();

    VkSurfaceCapabilitiesKHR caps{};
    if (!succeeded(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_device, m_surface, &caps),
                   "vkGetPhysicalDeviceSurfaceCapabilitiesKHR")) {
        return SwapchainStatus::Failed;
    }
    const VkExtent2D extent = chooseExtent(caps,
                                           VkExtent2D{.width = frame.width, .height = frame.height});
    if (extent.width == 0 || extent.height == 0) {
        return SwapchainStatus::ZeroSize; // 最小化中など。描かずに次の機会を待つ
    }

    std::uint32_t format_count = 0;
    if (!succeeded(vkGetPhysicalDeviceSurfaceFormatsKHR(physical_device,
                                                        m_surface,
                                                        &format_count,
                                                        nullptr),
                   "vkGetPhysicalDeviceSurfaceFormatsKHR")) {
        return SwapchainStatus::Failed;
    }
    std::vector<VkSurfaceFormatKHR> formats(format_count);
    if (!succeeded(vkGetPhysicalDeviceSurfaceFormatsKHR(physical_device,
                                                        m_surface,
                                                        &format_count,
                                                        formats.data()),
                   "vkGetPhysicalDeviceSurfaceFormatsKHR")) {
        return SwapchainStatus::Failed;
    }
    formats.resize(format_count);
    const std::optional<VkSurfaceFormatKHR> surface_format = chooseSurfaceFormat(formats);
    if (!surface_format) {
        log::error(kLogCategory, "The surface reports no formats");
        return SwapchainStatus::Failed;
    }
    if (!isSrgbFormat(surface_format->format)) {
        log::warning(kLogCategory,
                     "No sRGB swapchain format; colors will look darker (VkFormat {})",
                     static_cast<int>(surface_format->format));
    }

    VkSwapchainCreateInfoKHR create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    create_info.surface = m_surface;
    create_info.minImageCount = chooseImageCount(caps);
    create_info.imageFormat = surface_format->format;
    create_info.imageColorSpace = surface_format->colorSpace;
    create_info.imageExtent = extent;
    create_info.imageArrayLayers = 1;
    create_info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    create_info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE; // 描画と表示は同じ queue
    create_info.preTransform = caps.currentTransform;
    create_info.compositeAlpha = chooseCompositeAlpha(caps.supportedCompositeAlpha);
    create_info.presentMode = VK_PRESENT_MODE_FIFO_KHR; // 垂直同期。どの GPU でも使える
    create_info.clipped = VK_TRUE;
    // 古い swapchain を渡すと、ドライバが資源を引き継げる（古いほうは呼び出し側で破棄する）
    create_info.oldSwapchain = old_swapchain;
    if (!succeeded(vkCreateSwapchainKHR(device, &create_info, nullptr, &m_swapchain),
                   "vkCreateSwapchainKHR")) {
        m_swapchain = VK_NULL_HANDLE;
        return SwapchainStatus::Failed;
    }
    m_format = surface_format->format;
    m_extent = extent;
    m_device->setObjectName(VK_OBJECT_TYPE_SWAPCHAIN_KHR, m_swapchain, "Viewport swapchain");

    std::uint32_t image_count = 0;
    if (!succeeded(vkGetSwapchainImagesKHR(device, m_swapchain, &image_count, nullptr),
                   "vkGetSwapchainImagesKHR")) {
        destroySwapchain();
        return SwapchainStatus::Failed;
    }
    m_images.resize(image_count);
    if (!succeeded(vkGetSwapchainImagesKHR(device, m_swapchain, &image_count, m_images.data()),
                   "vkGetSwapchainImagesKHR")) {
        destroySwapchain();
        return SwapchainStatus::Failed;
    }
    m_images.resize(image_count);

    for (std::uint32_t i = 0; i < image_count; ++i) {
        const VkImage image = m_images.at(i);
        m_device->setObjectName(VK_OBJECT_TYPE_IMAGE, image, std::format("Swapchain image {}", i));

        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = image;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = m_format;
        view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        view_info.subresourceRange.levelCount = 1;
        view_info.subresourceRange.layerCount = 1;
        VkImageView view = VK_NULL_HANDLE;
        if (!succeeded(vkCreateImageView(device, &view_info, nullptr, &view), "vkCreateImageView")) {
            destroySwapchain();
            return SwapchainStatus::Failed;
        }
        m_imageViews.push_back(view);
        m_device->setObjectName(VK_OBJECT_TYPE_IMAGE_VIEW,
                                view,
                                std::format("Swapchain image view {}", i));

        const VkSemaphore render_finished = createSemaphore(device);
        if (render_finished == VK_NULL_HANDLE) {
            log::error(kLogCategory, "vkCreateSemaphore failed");
            destroySwapchain();
            return SwapchainStatus::Failed;
        }
        m_renderFinished.push_back(render_finished);
        m_device->setObjectName(VK_OBJECT_TYPE_SEMAPHORE,
                                render_finished,
                                std::format("Swapchain image {} render finished", i));
    }

    m_depth = DepthBuffer::create(*m_device,
                                  DepthBufferDesc{.width = m_extent.width,
                                                  .height = m_extent.height,
                                                  .format = m_device->depthFormat(),
                                                  .name = "Viewport depth buffer"});
    if (!m_depth) {
        destroySwapchain(); // 理由はログに出ている
        return SwapchainStatus::Failed;
    }

    m_requestedExtent = VkExtent2D{.width = frame.width, .height = frame.height};
    ++m_generation;
    if (m_generation == 1) {
        log::info(kLogCategory,
                  "Swapchain created: {}x{}, {} images, VkFormat {}, FIFO",
                  m_extent.width,
                  m_extent.height,
                  image_count,
                  static_cast<int>(m_format));
    } else {
        // リサイズ中は何度も作り直すので Debug にする
        log::debug(kLogCategory,
                   "Swapchain recreated: {}x{}, {} images",
                   m_extent.width,
                   m_extent.height,
                   image_count);
    }
    return SwapchainStatus::Ready;
}

Surface::SwapchainStatus Surface::recreateSwapchain(const rhi::FrameDesc& frame)
{
    if (m_swapchain != VK_NULL_HANDLE) {
        // 送った処理が今の swapchain の画像と semaphore を使い終わるまで待つ。
        // 作り直しはリサイズのときだけなので、フレームごとの fence ではなく device 全体で待つ
        if (!succeeded(vkDeviceWaitIdle(m_device->handle()), "vkDeviceWaitIdle")) {
            return SwapchainStatus::Failed;
        }
    }
    // 画像の view と semaphore は作り直す。swapchain 本体は新しいものに引き継いでから破棄する
    const VkSwapchainKHR old_swapchain = std::exchange(m_swapchain, VK_NULL_HANDLE);
    destroySwapchain();
    const SwapchainStatus status = createSwapchain(frame, old_swapchain);
    if (old_swapchain != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(m_device->handle(), old_swapchain, nullptr);
    }
    if (status != SwapchainStatus::Ready) {
        // 大きさが 0（最小化中）なら swapchain を持たないまま。元に戻ったときに作る
        return status;
    }
    // 形式が変わっていれば pipeline を作り直す。GPU は上で待ったので、前の pipeline は使われていない
    const VkFormat depth_format = m_depth ? m_depth->format() : VK_FORMAT_UNDEFINED;
    const RenderTargetFormats formats{.color = fromVkFormat(m_format),
                                      .depth = fromVkFormat(depth_format)};
    if (m_recorder != nullptr && formats.color == Format::Undefined) {
        log::error(kLogCategory,
                   "The swapchain format (VkFormat {}) is not supported by the renderer",
                   static_cast<int>(m_format));
    }
    if (m_recorder != nullptr && !m_recorder->prepare(formats)) {
        destroySwapchain(); // 描けないので次のフレームでやり直す
        return SwapchainStatus::Failed;
    }
    m_needsRecreate = false;
    return status;
}

void Surface::destroySwapchain() noexcept
{
    const VkDevice device = m_device->handle();
    m_depth.reset();
    for (const VkSemaphore semaphore : m_renderFinished) {
        vkDestroySemaphore(device, semaphore, nullptr);
    }
    m_renderFinished.clear();
    for (const VkImageView view : m_imageViews) {
        vkDestroyImageView(device, view, nullptr);
    }
    m_imageViews.clear();
    m_images.clear(); // swapchain の画像は swapchain と一緒に破棄される
    if (m_swapchain != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(device, m_swapchain, nullptr);
        m_swapchain = VK_NULL_HANDLE;
    }
    m_format = VK_FORMAT_UNDEFINED;
    m_extent = VkExtent2D{};
}

rhi::FrameResult Surface::renderFrame(const rhi::FrameDesc& frame)
{
    if (m_broken) {
        return rhi::FrameResult::Failed;
    }
    if (frame.width == 0 || frame.height == 0) {
        return rhi::FrameResult::Skipped; // 最小化中など。元に戻ったら描く
    }
    // 描くのは必要なときだけなので、描けなかったフレームを次のフレームまで放っておけない。
    // swapchain が古くなっていたら、作り直して 1 回だけやり直す
    rhi::FrameResult result = renderOnce(frame);
    if (result == rhi::FrameResult::OutOfDate) {
        result = renderOnce(frame);
    }
    return result;
}

std::vector<rhi::FrameTiming> Surface::takeFrameTimings()
{
    if (m_timer != nullptr) {
        // 次に使う番号が、いちばん古いフレーム
        for (std::uint32_t i = 0; i < kFramesInFlight; ++i) {
            const std::uint32_t index = (m_frameIndex + i) % kFramesInFlight;
            if (vkGetFenceStatus(m_device->handle(), m_frames.at(index).inFlight) == VK_SUCCESS) {
                collectTiming(index);
            }
        }
    }
    return std::exchange(m_timings, {});
}

void Surface::collectTiming(std::uint32_t frame_index)
{
    if (m_timer == nullptr) {
        return;
    }
    if (const std::optional<rhi::FrameTiming> timing = m_timer->take(frame_index)) {
        m_timings.push_back(*timing);
    }
}

rhi::FrameResult Surface::renderOnce(const rhi::FrameDesc& frame)
{
    // surface の今の大きさを毎フレーム調べる。最小化中に acquire / present が成功する
    // ドライバ（Intel など）もあるので、VK_ERROR_OUT_OF_DATE_KHR だけに頼らない（#62）
    VkSurfaceCapabilitiesKHR caps{};
    if (!succeeded(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_device->physicalDevice(),
                                                             m_surface,
                                                             &caps),
                   "vkGetPhysicalDeviceSurfaceCapabilitiesKHR")) {
        return rhi::FrameResult::Failed;
    }
    const VkExtent2D requested{.width = frame.width, .height = frame.height};
    const SurfaceExtentState extent_state = checkSurfaceExtent(m_extent, caps, requested);
    if (extent_state == SurfaceExtentState::ZeroSize) {
        // swapchain は残しておき、元の大きさに戻ったらそのまま使う
        return rhi::FrameResult::Skipped;
    }

    const bool size_changed = frame.width != m_requestedExtent.width
                              || frame.height != m_requestedExtent.height;
    if (m_swapchain == VK_NULL_HANDLE || m_needsRecreate || size_changed
        || extent_state == SurfaceExtentState::Changed) {
        switch (recreateSwapchain(frame)) {
        case SwapchainStatus::Ready:
            break;
        case SwapchainStatus::ZeroSize:
            return rhi::FrameResult::Skipped;
        case SwapchainStatus::Failed:
            return rhi::FrameResult::Failed; // 理由はログに出ている
        }
    }

    const VkDevice device = m_device->handle();
    const Frame& current = m_frames.at(m_frameIndex);

    // 2 フレーム前に同じ Frame で送った処理が終わるのを待つ（それまで command buffer を使い回せない）
    if (!succeeded(vkWaitForFences(device, 1, &current.inFlight, VK_TRUE, kNoTimeout),
                   "vkWaitForFences")) {
        return rhi::FrameResult::Failed;
    }
    collectTiming(m_frameIndex); // 同じ query を書き直す前に読む

    std::uint32_t image_index = 0;
    const VkResult acquired = vkAcquireNextImageKHR(device,
                                                    m_swapchain,
                                                    kNoTimeout,
                                                    current.imageAvailable,
                                                    VK_NULL_HANDLE,
                                                    &image_index);
    if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
        // semaphore は signal されないので、そのまま作り直してよい
        m_needsRecreate = true;
        log::debug(kLogCategory, "Swapchain is out of date (acquire)");
        return rhi::FrameResult::OutOfDate;
    }
    if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR) {
        static_cast<void>(succeeded(acquired, "vkAcquireNextImageKHR"));
        return rhi::FrameResult::Failed;
    }

    // ここから先で失敗したら、取得した画像と semaphore を abandonFrame で後始末する
    if (!succeeded(vkResetCommandPool(device, current.commandPool, 0), "vkResetCommandPool")) {
        return abandonFrame(current, false);
    }
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!succeeded(vkBeginCommandBuffer(current.commandBuffer, &begin_info),
                   "vkBeginCommandBuffer")) {
        return abandonFrame(current, false);
    }
    recordFrame(current.commandBuffer, image_index, frame);
    if (!succeeded(vkEndCommandBuffer(current.commandBuffer), "vkEndCommandBuffer")) {
        return abandonFrame(current, false);
    }

    const VkSemaphore render_finished = m_renderFinished.at(image_index);

    VkSemaphoreSubmitInfo wait_info{};
    wait_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    wait_info.semaphore = current.imageAvailable;
    // 画像への書き込み（クリア）の前に、取得の完了を待つ
    wait_info.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

    VkSemaphoreSubmitInfo signal_info{};
    signal_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    signal_info.semaphore = render_finished;
    signal_info.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

    VkCommandBufferSubmitInfo command_info{};
    command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    command_info.commandBuffer = current.commandBuffer;

    VkSubmitInfo2 submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit.waitSemaphoreInfoCount = 1;
    submit.pWaitSemaphoreInfos = &wait_info;
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &command_info;
    submit.signalSemaphoreInfoCount = 1;
    submit.pSignalSemaphoreInfos = &signal_info;

    // fence は送信の直前に戻す
    if (!succeeded(vkResetFences(device, 1, &current.inFlight), "vkResetFences")) {
        return abandonFrame(current, false);
    }
    if (!succeeded(vkQueueSubmit2(m_device->queue(), 1, &submit, current.inFlight),
                   "vkQueueSubmit2")) {
        return abandonFrame(current, true);
    }
    if (m_timer != nullptr && frame.timingId) {
        m_timer->submitted(m_frameIndex, *frame.timingId);
    }
    m_frameIndex = (m_frameIndex + 1) % kFramesInFlight;

    VkPresentInfoKHR present{};
    present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &render_finished;
    present.swapchainCount = 1;
    present.pSwapchains = &m_swapchain;
    present.pImageIndices = &image_index;
    const VkResult presented = vkQueuePresentKHR(m_device->queue(), &present);

    if (presented == VK_ERROR_OUT_OF_DATE_KHR) {
        // render finished の semaphore が signal されたまま残ることがあるが、作り直しで破棄する
        m_needsRecreate = true;
        log::debug(kLogCategory, "Swapchain is out of date (present)");
        return rhi::FrameResult::OutOfDate;
    }
    if (presented != VK_SUCCESS && presented != VK_SUBOPTIMAL_KHR) {
        static_cast<void>(succeeded(presented, "vkQueuePresentKHR"));
        return rhi::FrameResult::Failed;
    }
    if (acquired == VK_SUBOPTIMAL_KHR || presented == VK_SUBOPTIMAL_KHR) {
        // 表示はできたが、ウィンドウに合っていない。次のフレームの前に作り直す
        m_needsRecreate = true;
        log::debug(kLogCategory, "Swapchain is suboptimal");
    }
    return rhi::FrameResult::Presented;
}

rhi::FrameResult Surface::abandonFrame(const Frame& frame, bool fence_reset)
{
    // 取得したままの画像は表示できないので、swapchain を作り直して手放す
    m_needsRecreate = true;

    const VkDevice device = m_device->handle();
    if (!fence_reset && !succeeded(vkResetFences(device, 1, &frame.inFlight), "vkResetFences")) {
        m_broken = true;
    }
    if (!m_broken) {
        // 取得の semaphore を待つだけの空の送信。semaphore を消費し、fence を signal させる
        // （そのままにすると、次にこの Frame で取得するときに signal 済みの semaphore を渡してしまう）
        VkSemaphoreSubmitInfo wait_info{};
        wait_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        wait_info.semaphore = frame.imageAvailable;
        wait_info.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

        VkSubmitInfo2 submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        submit.waitSemaphoreInfoCount = 1;
        submit.pWaitSemaphoreInfos = &wait_info;
        if (!succeeded(vkQueueSubmit2(m_device->queue(), 1, &submit, frame.inFlight),
                       "vkQueueSubmit2 (abandon frame)")) {
            m_broken = true;
        }
    }
    if (m_broken) {
        // fence と semaphore を元に戻せないので、次のフレームで待ち続けないよう描画を止める
        log::error(kLogCategory, "The GPU is not usable any more; rendering stopped");
    }
    return rhi::FrameResult::Failed;
}

void Surface::recordFrame(VkCommandBuffer command_buffer,
                          std::uint32_t image_index,
                          const rhi::FrameDesc& frame)
{
    const rhi::Color& color = frame.clearColor;
    const VkImage image = m_images.at(image_index);
    const FrameContext context{.extent = Extent2D{.width = m_extent.width,
                                                  .height = m_extent.height},
                               .frameIndex = m_frameIndex,
                               .camera = frame.camera,
                               .brushCursor = frame.brushCursor,
                               .stroke = frame.stroke,
                               .displayChannel = frame.displayChannel,
                               .environmentRotation = frame.environmentRotation};

    const bool measured = m_timer != nullptr && frame.timingId.has_value();
    if (measured) {
        m_timer->recordBegin(command_buffer, m_frameIndex);
    }

    // 画面に描く前に、テクスチャへの描画（ペイントの合成など。#81）を記録する。
    // このフレームの fence は記録の前に待っている（renderOnce）
    if (m_recorder != nullptr) {
        CommandList commands(*m_device, command_buffer);
        m_recorder->recordOffscreen(commands, context);
    }

    // 前の内容は要らない（全体をクリアする）ので UNDEFINED から移す。
    // 待つ段階を取得の semaphore の待ち（COLOR_ATTACHMENT_OUTPUT）とそろえ、取得の完了後に移す
    VkImageMemoryBarrier2 to_attachment = colorImageBarrier(image);
    to_attachment.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    to_attachment.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    to_attachment.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    to_attachment.srcAccessMask = VK_ACCESS_2_NONE;
    to_attachment.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    to_attachment.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    pipelineBarrier(command_buffer, to_attachment);
    // 深度バッファは swapchain と一緒に作るので、描くときには必ずある
    if (m_depth) {
        pipelineBarrier(command_buffer, depthAttachmentBarrier(m_depth->handle()));
    }

    VkRenderingAttachmentInfo attachment{};
    attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    attachment.imageView = m_imageViews.at(image_index);
    attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    // 色はリニアで渡す。sRGB の形式なので書き込み時に sRGB に変換される（ADR-012）
    attachment.clearValue.color.float32[0] = color.r;
    attachment.clearValue.color.float32[1] = color.g;
    attachment.clearValue.color.float32[2] = color.b;
    attachment.clearValue.color.float32[3] = color.a;

    VkRenderingInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea.extent = m_extent;
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &attachment;
    VkRenderingAttachmentInfo depth_attachment{};
    if (m_depth) {
        depth_attachment = depthAttachmentInfo(m_depth->view());
        rendering.pDepthAttachment = &depth_attachment;
    }
    vkCmdBeginRendering(command_buffer, &rendering);
    if (m_recorder != nullptr) {
        CommandList commands(*m_device, command_buffer);
        m_recorder->record(commands, context);
    }
    vkCmdEndRendering(command_buffer);

    // 表示に渡す。表示側の待ちは render finished の semaphore が担うので、後ろの段階は無し
    VkImageMemoryBarrier2 to_present = colorImageBarrier(image);
    to_present.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    to_present.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    to_present.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    to_present.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    to_present.dstStageMask = VK_PIPELINE_STAGE_2_NONE;
    to_present.dstAccessMask = VK_ACCESS_2_NONE;
    pipelineBarrier(command_buffer, to_present);
    if (measured) {
        m_timer->recordEnd(command_buffer, m_frameIndex);
    }
}

} // namespace ppa3d::rhi::vk
