#include "core/StrokeTiming.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ppa3d::core {

namespace {

constexpr std::size_t kMedianPercent = 50;
constexpr std::size_t kP95Percent = 95;

double millisecondsBetween(TimingClock::time_point begin, TimingClock::time_point end)
{
    return std::chrono::duration<double, std::milli>(end - begin).count();
}

std::string describeSummary(std::string_view name, const TimingSummary& summary)
{
    if (summary.count == 0) {
        return std::format("{} n/a", name);
    }
    return std::format("{} {:.1f}/{:.1f}/{:.1f}", name, summary.median, summary.p95, summary.max);
}

} // namespace

TimingSummary summarizeTimings(std::vector<double> values)
{
    if (values.empty()) {
        return {};
    }
    std::ranges::sort(values);
    // 最近順位法：小さい方から ceil(n × percent / 100) 番目
    const auto at_percent = [&values](std::size_t percent) {
        const std::size_t rank = ((values.size() * percent) + 99) / 100;
        return values.at(rank - 1);
    };
    return TimingSummary{.count = values.size(),
                         .median = at_percent(kMedianPercent),
                         .p95 = at_percent(kP95Percent),
                         .max = values.back()};
}

std::string describe(const StrokeTimingReport& report)
{
    const std::string first = report.firstLatency ? std::format("{:.1f}", *report.firstLatency)
                                                  : std::string("n/a");
    return std::format("{} frames, {} stamps; median/p95/max ms: {} (first {}), {}, {}, {}",
                       report.cpu.count,
                       report.stamps,
                       describeSummary("latency", report.latency),
                       first,
                       describeSummary("interval", report.interval),
                       describeSummary("cpu", report.cpu),
                       describeSummary("gpu", report.gpu));
}

void StrokeTiming::addInput(TimingClock::time_point received, std::size_t stamps)
{
    m_stamps += stamps;
    if (!m_oldestInput) {
        m_oldestInput = received;
    }
}

void StrokeTiming::beginFrame(std::uint64_t timing_id, TimingClock::time_point now)
{
    m_pending.insert_or_assign(timing_id,
                               PendingFrame{.started = now,
                                            .oldestInput = std::exchange(m_oldestInput,
                                                                         std::nullopt),
                                            .first = !m_previousFrame});
    if (m_previousFrame) {
        m_intervals.push_back(millisecondsBetween(*m_previousFrame, now));
    }
    m_previousFrame = now;
}

void StrokeTiming::endFrame(std::uint64_t timing_id, TimingClock::time_point now, bool presented)
{
    const auto frame = m_pending.find(timing_id);
    if (frame == m_pending.end()) {
        return;
    }
    if (!presented) {
        m_pending.erase(frame);
        return;
    }
    m_cpuTimes.push_back(millisecondsBetween(frame->second.started, now));
}

void StrokeTiming::addGpuResult(std::uint64_t timing_id,
                                TimingClock::time_point finished,
                                double gpu_ms)
{
    const auto frame = m_pending.find(timing_id);
    if (frame == m_pending.end()) {
        return;
    }
    m_gpuTimes.push_back(gpu_ms);
    if (frame->second.oldestInput) {
        const double latency = millisecondsBetween(*frame->second.oldestInput, finished);
        m_latencies.push_back(latency);
        if (frame->second.first) {
            m_firstLatency = latency;
        }
    }
    m_pending.erase(frame);
}

StrokeTimingReport StrokeTiming::report() const
{
    return StrokeTimingReport{.stamps = m_stamps,
                              .latency = summarizeTimings(m_latencies),
                              .firstLatency = m_firstLatency,
                              .interval = summarizeTimings(m_intervals),
                              .cpu = summarizeTimings(m_cpuTimes),
                              .gpu = summarizeTimings(m_gpuTimes)};
}

} // namespace ppa3d::core
