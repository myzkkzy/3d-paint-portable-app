#include "core/Log.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {

using ppa3d::core::LogConfig;
using ppa3d::core::LogLevel;
using ppa3d::core::LogSession;
namespace corelog = ppa3d::core::log;

struct Entry
{
    LogLevel level;
    std::string category;
    std::string message;
};

/// コールバックだけに出す設定（デバッガ出力・ファイルなし）
LogConfig callbackConfig(std::vector<Entry>& entries, LogLevel level)
{
    LogConfig config;
    config.level = level;
    config.debuggerOutput = false;
    config.callback =
        [&entries](LogLevel entry_level, std::string_view category, std::string_view message) {
            entries.push_back(Entry{.level = entry_level,
                                    .category = std::string(category),
                                    .message = std::string(message)});
        };
    return config;
}

/// テストごとの一時フォルダ（日本語を含む。ポータブル版を日本語のフォルダに置いた場合を想定）
/// 今のテストの名前（スイート名.テスト名。/ は _ にする）。一時フォルダの名前に使い、
/// ctest が並列に実行しても、ほかのテストのフォルダとぶつからないようにする
std::string currentTestName()
{
    const ::testing::TestInfo* info = ::testing::UnitTest::GetInstance()->current_test_info();
    std::string name = std::string(info->test_suite_name()) + "." + info->name();
    std::ranges::replace(name, '/', '_');
    return name;
}

class TempDir
{
public:
    TempDir()
        : m_path(std::filesystem::temp_directory_path()
                 / (std::filesystem::path(u8"ppa3d-ログテスト-") += currentTestName()))
    {
        std::error_code error;
        std::filesystem::remove_all(m_path, error);
    }
    ~TempDir()
    {
        try {
            std::error_code error;
            std::filesystem::remove_all(m_path, error);
            // NOLINTNEXTLINE(bugprone-empty-catch): デストラクタから例外を出さない。消せなくてもテストは続ける
        } catch (...) {
        }
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    TempDir(TempDir&&) = delete;
    TempDir& operator=(TempDir&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const { return m_path; }

private:
    std::filesystem::path m_path;
};

std::string readFile(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

} // namespace

TEST(Log, NothingIsLoggedWithoutSession)
{
    EXPECT_FALSE(ppa3d::core::shouldLog(LogLevel::Critical));
    corelog::info("test", "dropped {}", 1); // 落ちないこと
}

TEST(Log, FiltersByLevel)
{
    std::vector<Entry> entries;
    const LogSession session(callbackConfig(entries, LogLevel::Info));

    EXPECT_FALSE(ppa3d::core::shouldLog(LogLevel::Debug));
    EXPECT_TRUE(ppa3d::core::shouldLog(LogLevel::Info));
    EXPECT_FALSE(ppa3d::core::shouldLog(LogLevel::Off));

    corelog::trace("test", "trace");
    corelog::debug("test", "debug");
    corelog::info("test", "info");
    corelog::warning("test", "warning");
    corelog::error("test", "error");
    corelog::critical("test", "critical");

    ASSERT_EQ(entries.size(), 4U);
    EXPECT_EQ(entries.at(0).level, LogLevel::Info);
    EXPECT_EQ(entries.at(1).level, LogLevel::Warning);
    EXPECT_EQ(entries.at(2).level, LogLevel::Error);
    EXPECT_EQ(entries.at(3).level, LogLevel::Critical);
}

TEST(Log, OffDisablesEverything)
{
    std::vector<Entry> entries;
    const LogSession session(callbackConfig(entries, LogLevel::Off));
    corelog::critical("test", "critical");
    EXPECT_TRUE(entries.empty());
}

TEST(Log, FormatsMessageAndKeepsCategory)
{
    std::vector<Entry> entries;
    const LogSession session(callbackConfig(entries, LogLevel::Trace));

    corelog::info("vulkan", "API {}.{} on {}", 1, 3, "GPU");

    ASSERT_EQ(entries.size(), 1U);
    EXPECT_EQ(entries.at(0).category, "vulkan");
    EXPECT_EQ(entries.at(0).message, "API 1.3 on GPU");
}

TEST(Log, StopsAfterSessionEnds)
{
    std::vector<Entry> entries;
    {
        const LogSession session(callbackConfig(entries, LogLevel::Trace));
        corelog::info("test", "inside");
    }
    corelog::info("test", "outside");
    EXPECT_FALSE(ppa3d::core::shouldLog(LogLevel::Critical));
    ASSERT_EQ(entries.size(), 1U);
    EXPECT_EQ(entries.at(0).message, "inside");
}

TEST(Log, OnlyOneSessionAtATime)
{
    std::vector<Entry> entries;
    const LogSession session(callbackConfig(entries, LogLevel::Info));
    EXPECT_THROW(LogSession(callbackConfig(entries, LogLevel::Info)), std::logic_error);
}

TEST(Log, WritesFileUnderNonAsciiPath)
{
    const TempDir dir;
    const std::filesystem::path file = dir.path() / "logs" / "3DPPA.log";
    {
        LogConfig config;
        config.level = LogLevel::Info;
        config.debuggerOutput = false;
        config.file = file;
        const LogSession session(config);
        EXPECT_TRUE(session.fileEnabled());
        corelog::info("test", "hello {}", "world");
    }
    ASSERT_TRUE(std::filesystem::exists(file));
    const std::string text = readFile(file);
    // 形式：[日時] [レベル] [tid スレッド] [分類] メッセージ
    EXPECT_NE(text.find("[info] "), std::string::npos) << text;
    EXPECT_NE(text.find("[test] hello world"), std::string::npos) << text;
}

TEST(Log, ContinuesWhenFileCannotBeOpened)
{
    const TempDir dir;
    // 同じ名前のファイルがあるとフォルダを作れない
    std::filesystem::create_directories(dir.path());
    std::ofstream(dir.path() / "logs") << "not a directory";

    std::vector<Entry> entries;
    LogConfig config = callbackConfig(entries, LogLevel::Info);
    config.file = dir.path() / "logs" / "3DPPA.log";
    const LogSession session(config);

    EXPECT_FALSE(session.fileEnabled());
    ASSERT_EQ(entries.size(), 1U);
    EXPECT_EQ(entries.at(0).level, LogLevel::Warning);
    EXPECT_EQ(entries.at(0).category, "log");
}
