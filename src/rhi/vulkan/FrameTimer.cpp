#include "rhi/vulkan/FrameTimer.h"

#include "core/Log.h"
#include "rhi/vulkan/Device.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

/// 1 フレームで書く timestamp の数（始めと終わり）
constexpr std::uint32_t kQueriesPerFrame = 2;

using Clock = std::chrono::steady_clock;

/// 同じ瞬間の、GPU の時計の値と CPU の時刻
struct ClockPair
{
    std::uint64_t gpuTicks = 0;
    Clock::time_point cpuTime;
};

std::optional<ClockPair> sampleClocks(VkDevice device)
{
#ifdef _WIN32
    // KHR と EXT は同じ型・同じ呼び出し方。有効にした方だけが読み込まれている
    const PFN_vkGetCalibratedTimestampsKHR get_timestamps = vkGetCalibratedTimestampsKHR != nullptr
                                                                ? vkGetCalibratedTimestampsKHR
                                                                : vkGetCalibratedTimestampsEXT;
    if (get_timestamps == nullptr) {
        return std::nullopt;
    }
    std::array<VkCalibratedTimestampInfoKHR, 2> infos{};
    infos.at(0).sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR;
    infos.at(0).timeDomain = VK_TIME_DOMAIN_DEVICE_KHR;
    infos.at(1).sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR;
    infos.at(1).timeDomain = VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR;
    std::array<std::uint64_t, 2> values{};
    std::uint64_t deviation = 0;
    if (get_timestamps(device,
                       static_cast<std::uint32_t>(infos.size()),
                       infos.data(),
                       values.data(),
                       &deviation)
        != VK_SUCCESS) {
        return std::nullopt;
    }
    // QueryPerformanceCounter の値を steady_clock の時刻に直す（今の両方の値との差を使う）
    LARGE_INTEGER counter{};
    LARGE_INTEGER frequency{};
    QueryPerformanceCounter(&counter);
    const Clock::time_point now = Clock::now();
    QueryPerformanceFrequency(&frequency);
    const auto elapsed_ticks = counter.QuadPart - static_cast<std::int64_t>(values.at(1));
    const std::chrono::duration<double> elapsed(static_cast<double>(elapsed_ticks)
                                                / static_cast<double>(frequency.QuadPart));
    return ClockPair{.gpuTicks = values.at(0),
                     .cpuTime = now - std::chrono::duration_cast<Clock::duration>(elapsed)};
#else
    static_cast<void>(device); // Windows 以外は未対応（ADR-004）
    return std::nullopt;
#endif
}

} // namespace

std::unique_ptr<FrameTimer> FrameTimer::create(const Device& device)
{
    if (!device.frameTimingEnabled()) {
        return nullptr;
    }
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(device.physicalDevice(), &properties);
    std::uint32_t family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device.physicalDevice(), &family_count, nullptr);
    std::vector<VkQueueFamilyProperties> families(family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(device.physicalDevice(),
                                             &family_count,
                                             families.data());
    const std::uint32_t valid_bits = families.at(device.queueFamily()).timestampValidBits;
    if (valid_bits == 0) {
        log::warning(kLogCategory, "Frame timing is not available: the queue has no timestamps");
        return nullptr;
    }

    auto timer = std::make_unique<FrameTimer>(Key{}, device);
    timer->m_period = static_cast<double>(properties.limits.timestampPeriod);
    timer->m_mask = valid_bits >= std::numeric_limits<std::uint64_t>::digits
                        ? std::numeric_limits<std::uint64_t>::max()
                        : (std::uint64_t{1} << valid_bits) - 1;
    VkQueryPoolCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    create_info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    create_info.queryCount = kQueriesPerFrame * kFramesInFlight;
    const VkResult result = vkCreateQueryPool(device.handle(),
                                              &create_info,
                                              nullptr,
                                              &timer->m_queryPool);
    if (result != VK_SUCCESS) {
        timer->m_queryPool = VK_NULL_HANDLE;
        log::warning(kLogCategory,
                     "Frame timing is not available: vkCreateQueryPool failed (VkResult {})",
                     static_cast<int>(result));
        return nullptr;
    }
    device.setObjectName(VK_OBJECT_TYPE_QUERY_POOL, timer->m_queryPool, "Frame timestamps");
    return timer;
}

FrameTimer::~FrameTimer()
{
    if (m_queryPool != VK_NULL_HANDLE) {
        vkDestroyQueryPool(m_device->handle(), m_queryPool, nullptr);
    }
}

void FrameTimer::recordBegin(VkCommandBuffer command_buffer, std::uint32_t frame_index) const
{
    const std::uint32_t first = frame_index * kQueriesPerFrame;
    vkCmdResetQueryPool(command_buffer, m_queryPool, first, kQueriesPerFrame);
    vkCmdWriteTimestamp2(command_buffer, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, m_queryPool, first);
}

void FrameTimer::recordEnd(VkCommandBuffer command_buffer, std::uint32_t frame_index) const
{
    vkCmdWriteTimestamp2(command_buffer,
                         VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                         m_queryPool,
                         (frame_index * kQueriesPerFrame) + 1);
}

void FrameTimer::submitted(std::uint32_t frame_index, std::uint64_t timing_id)
{
    m_submitted.at(frame_index) = timing_id;
}

std::optional<rhi::FrameTiming> FrameTimer::take(std::uint32_t frame_index)
{
    const std::optional<std::uint64_t> timing_id = std::exchange(m_submitted.at(frame_index),
                                                                 std::nullopt);
    if (!timing_id) {
        return std::nullopt;
    }
    std::array<std::uint64_t, kQueriesPerFrame> ticks{};
    // fence の完了の後なので結果はそろっている。待つ指定（WAIT）は付けない
    if (vkGetQueryPoolResults(m_device->handle(),
                              m_queryPool,
                              frame_index * kQueriesPerFrame,
                              kQueriesPerFrame,
                              sizeof(ticks),
                              ticks.data(),
                              sizeof(std::uint64_t),
                              VK_QUERY_RESULT_64_BIT)
        != VK_SUCCESS) {
        return std::nullopt;
    }
    const std::optional<ClockPair> clocks = sampleClocks(m_device->handle());
    if (!clocks) {
        return std::nullopt;
    }
    const auto nanoseconds = [this](std::uint64_t begin, std::uint64_t end) {
        return std::chrono::duration<double, std::nano>(static_cast<double>((end - begin) & m_mask)
                                                        * m_period);
    };
    const std::chrono::duration<double, std::milli> gpu_time = nanoseconds(ticks.at(0), ticks.at(1));
    const auto age = std::chrono::duration_cast<Clock::duration>(
        nanoseconds(ticks.at(1), clocks->gpuTicks));
    return rhi::FrameTiming{.id = *timing_id,
                            .gpuFinished = clocks->cpuTime - age,
                            .gpuMilliseconds = gpu_time.count()};
}

} // namespace ppa3d::rhi::vk
