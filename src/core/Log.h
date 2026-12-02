#pragma once

// ログの窓口（ADR-016）
//   すべてのモジュール（Qt を使わない core / io / render / rhi も含む）は、ここからログを出す。
//   実装は spdlog だが、このヘッダは spdlog を公開しない（Log.cpp だけが使う）。
//   出力先は app が LogSession で決める。Qt のログ（qDebug など）も app がここへ流す。
//
// 使い方：
//   ppa3d::core::log::info("vulkan", "API version {}.{}", major, minor);
//   書式は std::format。出力しないレベルなら文字列を組み立てない。
//   分類（category）は "app"・"qt"・"vulkan"・"render" のような短い英小文字。
//   ログは翻訳しない（英語で書く。ADR-011）。

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <string_view>
#include <utility>

namespace ppa3d::core {

/// ログの重大度。数値が大きいほど重い
enum class LogLevel : std::uint8_t {
    Trace,
    Debug,
    Info,
    Warning,
    Error,
    Critical,
    Off, ///< LogConfig::level に指定するとすべて出さない
};

/// ログを受け取るコールバック（テストや UI での表示用）。
/// 複数のスレッドから呼ばれることがあるが、呼び出しは窓口の中で直列化される
using LogCallback
    = std::function<void(LogLevel level, std::string_view category, std::string_view message)>;

/// ログファイルの既定の上限（これを超えたら次のファイルに切り替える）
inline constexpr std::size_t kDefaultLogFileSize = std::size_t{5} * 1024 * 1024;
/// 残す古いログファイルの既定の数
inline constexpr std::size_t kDefaultLogFileCount = 3;

/// ログの出力先と出力レベル
struct LogConfig
{
    /// このレベル以上を出す
    LogLevel level = LogLevel::Info;

    /// ログファイル。空ならファイルには書かない。
    /// 開けない場合（書き込み禁止の場所など）はファイル出力だけを諦める（LogSession::fileEnabled）
    std::filesystem::path file;
    /// ファイルがこの大きさを超えたら、3DPPA.1.log のように番号を付けて残す
    std::size_t maxFileSize = kDefaultLogFileSize;
    /// 残す古いファイルの数
    std::size_t maxFiles = kDefaultLogFileCount;

    /// デバッガの出力ウィンドウ（OutputDebugString）に出す。デバッガが無いときは何もしない
    bool debuggerOutput = true;

    /// 指定すると、出力するログをすべて渡す
    LogCallback callback;
};

/// ログの出力を開始し、破棄時に書き出して終了する（RAII）。
/// 同時に存在できるのは 1 つだけ（2 つ目を作ると std::logic_error）。
/// LogSession が無い間のログは捨てる。
class LogSession
{
public:
    explicit LogSession(const LogConfig& config);
    ~LogSession();

    LogSession(const LogSession&) = delete;
    LogSession& operator=(const LogSession&) = delete;
    LogSession(LogSession&&) = delete;
    LogSession& operator=(LogSession&&) = delete;

    /// ログファイルに書けているか
    [[nodiscard]] bool fileEnabled() const noexcept { return m_fileEnabled; }

private:
    bool m_fileEnabled = false;
};

/// このレベルのログが出力されるか（LogSession が無ければ false）
[[nodiscard]] bool shouldLog(LogLevel level) noexcept;

/// 組み立て済みのメッセージを出力する。通常は log::info などを使う
void writeLog(LogLevel level, std::string_view category, std::string_view message);

namespace log {

template<class... Args>
void write(LogLevel level,
           std::string_view category,
           std::format_string<Args...> fmt,
           Args&&... args)
{
    if (!shouldLog(level)) {
        return;
    }
    writeLog(level, category, std::format(fmt, std::forward<Args>(args)...));
}

template<class... Args>
void trace(std::string_view category, std::format_string<Args...> fmt, Args&&... args)
{
    write(LogLevel::Trace, category, fmt, std::forward<Args>(args)...);
}

template<class... Args>
void debug(std::string_view category, std::format_string<Args...> fmt, Args&&... args)
{
    write(LogLevel::Debug, category, fmt, std::forward<Args>(args)...);
}

template<class... Args>
void info(std::string_view category, std::format_string<Args...> fmt, Args&&... args)
{
    write(LogLevel::Info, category, fmt, std::forward<Args>(args)...);
}

template<class... Args>
void warning(std::string_view category, std::format_string<Args...> fmt, Args&&... args)
{
    write(LogLevel::Warning, category, fmt, std::forward<Args>(args)...);
}

template<class... Args>
void error(std::string_view category, std::format_string<Args...> fmt, Args&&... args)
{
    write(LogLevel::Error, category, fmt, std::forward<Args>(args)...);
}

template<class... Args>
void critical(std::string_view category, std::format_string<Args...> fmt, Args&&... args)
{
    write(LogLevel::Critical, category, fmt, std::forward<Args>(args)...);
}

} // namespace log

} // namespace ppa3d::core
