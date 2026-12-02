#include "core/Log.h"

#include <spdlog/logger.h>
#include <spdlog/sinks/rotating_file_sink.h>
#ifdef _WIN32
#include <spdlog/sinks/msvc_sink.h>
#endif

#include <atomic>
#include <exception>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

// Windows では日本語を含むパスに書くため、spdlog のファイル名は wchar_t でなければならない
// （cmake/vcpkg-triplets の SPDLOG_WCHAR_FILENAMES）
#if defined(_WIN32) && !defined(SPDLOG_WCHAR_FILENAMES)
#error "spdlog must be built with SPDLOG_WCHAR_FILENAMES on Windows"
#endif

namespace ppa3d::core {

namespace {

/// ログの出力状態（プロセスで 1 つ）。LogSession が作成・破棄する
struct LogState
{
    std::mutex mutex;
    std::shared_ptr<spdlog::logger> logger;
    LogCallback callback;
    bool active = false;
    /// shouldLog() をロックなしで判定するために、出力レベルだけ atomic で持つ
    std::atomic<LogLevel> level{LogLevel::Off};
};

LogState& logState()
{
    static LogState state;
    return state;
}

spdlog::level::level_enum toSpdlogLevel(LogLevel level) noexcept
{
    switch (level) {
    case LogLevel::Trace:
        return spdlog::level::trace;
    case LogLevel::Debug:
        return spdlog::level::debug;
    case LogLevel::Info:
        return spdlog::level::info;
    case LogLevel::Warning:
        return spdlog::level::warn;
    case LogLevel::Error:
        return spdlog::level::err;
    case LogLevel::Critical:
        return spdlog::level::critical;
    case LogLevel::Off:
        break;
    }
    return spdlog::level::off;
}

spdlog::filename_t toSpdlogFilename(const std::filesystem::path& path)
{
#ifdef SPDLOG_WCHAR_FILENAMES
    return path.wstring();
#else
    return path.string();
#endif
}

std::string toUtf8(const std::filesystem::path& path)
{
    const std::u8string utf8 = path.u8string();
    return {utf8.begin(), utf8.end()};
}

} // namespace

LogSession::LogSession(const LogConfig& config)
{
    LogState& state = logState();
    std::string file_error;
    {
        const std::scoped_lock lock(state.mutex);
        if (state.active) {
            throw std::logic_error("LogSession already exists");
        }

        std::vector<spdlog::sink_ptr> sinks;
#ifdef _WIN32
        if (config.debuggerOutput) {
            // true：デバッガが接続されているときだけ OutputDebugString を呼ぶ
            sinks.push_back(std::make_shared<spdlog::sinks::msvc_sink_mt>(true));
        }
#endif
        if (!config.file.empty()) {
            try {
                if (config.file.has_parent_path()) {
                    std::filesystem::create_directories(config.file.parent_path());
                }
                sinks.push_back(
                    std::make_shared<spdlog::sinks::rotating_file_sink_mt>(toSpdlogFilename(
                                                                               config.file),
                                                                           config.maxFileSize,
                                                                           config.maxFiles));
                m_fileEnabled = true;
            } catch (const std::exception& e) {
                // 書き込めない場所（読み取り専用のメディアなど）でも起動できるように、ファイル出力だけ諦める
                file_error = e.what();
            }
        }

        auto logger = std::make_shared<spdlog::logger>("ppa3d", sinks.begin(), sinks.end());
        logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] [tid %t] %v");
        logger->set_level(toSpdlogLevel(config.level));
        // 異常終了しても重要なログが残るように、Warning 以上はすぐに書き出す
        logger->flush_on(spdlog::level::warn);

        state.logger = std::move(logger);
        state.callback = config.callback;
        state.active = true;
        state.level.store(config.level, std::memory_order_release);
    }

    if (!file_error.empty()) {
        log::warning("log", "Cannot open log file '{}': {}", toUtf8(config.file), file_error);
    }
}

LogSession::~LogSession()
{
    LogState& state = logState();
    std::shared_ptr<spdlog::logger> logger;
    {
        const std::scoped_lock lock(state.mutex);
        state.level.store(LogLevel::Off, std::memory_order_release);
        logger = std::move(state.logger);
        state.callback = nullptr;
        state.active = false;
    }
    if (logger) {
        logger->flush();
    }
}

bool shouldLog(LogLevel level) noexcept
{
    const LogLevel current = logState().level.load(std::memory_order_acquire);
    return level != LogLevel::Off && current != LogLevel::Off && level >= current;
}

void writeLog(LogLevel level, std::string_view category, std::string_view message)
{
    if (!shouldLog(level)) {
        return;
    }
    LogState& state = logState();
    const std::scoped_lock lock(state.mutex);
    if (!state.active) {
        return;
    }
    if (state.callback) {
        state.callback(level, category, message);
    }
    if (state.logger) {
        state.logger->log(toSpdlogLevel(level), "[{}] {}", category, message);
    }
}

} // namespace ppa3d::core
