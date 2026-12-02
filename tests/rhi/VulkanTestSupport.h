#pragma once

// Vulkan のテスト（gpu ラベル）で共通に使う道具

#include "core/Log.h"
#include "rhi/vulkan/Instance.h"

#include <algorithm>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace ppa3d::test {

struct LogEntry
{
    core::LogLevel level;
    std::string category;
    std::string message;
};

/// ログを集める。Validation Layer は別のスレッドから呼ぶことがあるので排他する
class LogCapture
{
public:
    core::LogConfig config()
    {
        core::LogConfig config;
        config.level = core::LogLevel::Trace;
        config.debuggerOutput = false;
        config.callback =
            [this](core::LogLevel level, std::string_view category, std::string_view message) {
                const std::scoped_lock lock(m_mutex);
                m_entries.push_back(LogEntry{.level = level,
                                             .category = std::string(category),
                                             .message = std::string(message)});
            };
        return config;
    }

    /// 分類 "vulkan" で Warning 以上のログ
    std::vector<LogEntry> vulkanProblems()
    {
        const std::scoped_lock lock(m_mutex);
        std::vector<LogEntry> result;
        std::ranges::copy_if(m_entries, std::back_inserter(result), [](const LogEntry& entry) {
            return entry.category == "vulkan" && entry.level >= core::LogLevel::Warning;
        });
        return result;
    }

    /// message に text を含むログ
    std::vector<LogEntry> find(std::string_view text)
    {
        const std::scoped_lock lock(m_mutex);
        std::vector<LogEntry> result;
        std::ranges::copy_if(m_entries, std::back_inserter(result), [text](const LogEntry& entry) {
            return entry.message.find(text) != std::string::npos;
        });
        return result;
    }

private:
    std::mutex m_mutex;
    std::vector<LogEntry> m_entries;
};

inline rhi::vk::InstanceDesc testInstanceDesc(bool validation)
{
    rhi::vk::InstanceDesc desc;
    desc.applicationName = "ppa3d_rhi_vulkan_gpu_tests";
    desc.applicationVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    desc.enableValidation = validation;
    return desc;
}

/// 失敗時の表示用に、ログのメッセージを改行でつなぐ
inline std::string describe(const std::vector<LogEntry>& entries)
{
    std::string text;
    for (const LogEntry& entry : entries) {
        text += entry.message;
        text += '\n';
    }
    return text;
}

} // namespace ppa3d::test
