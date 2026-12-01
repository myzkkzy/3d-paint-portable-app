// Vulkan の instance（#20）。実際のローダーとドライバを使うので gpu ラベル（CI では実行しない）

#include "core/Log.h"
#include "rhi/vulkan/Instance.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace {

using p3d::core::LogConfig;
using p3d::core::LogLevel;
using p3d::core::LogSession;
using p3d::rhi::vk::Instance;
using p3d::rhi::vk::InstanceDesc;

struct Entry
{
    LogLevel level;
    std::string category;
    std::string message;
};

/// ログを集める。Validation Layer は別のスレッドから呼ぶことがあるので排他する
class LogCapture
{
public:
    LogConfig config()
    {
        LogConfig config;
        config.level = LogLevel::Trace;
        config.debuggerOutput = false;
        config.callback =
            [this](LogLevel level, std::string_view category, std::string_view message) {
                const std::scoped_lock lock(m_mutex);
                m_entries.push_back(Entry{.level = level,
                                          .category = std::string(category),
                                          .message = std::string(message)});
            };
        return config;
    }

    /// 分類 "vulkan" で Warning 以上のログ
    std::vector<Entry> vulkanProblems()
    {
        const std::scoped_lock lock(m_mutex);
        std::vector<Entry> result;
        std::ranges::copy_if(m_entries, std::back_inserter(result), [](const Entry& entry) {
            return entry.category == "vulkan" && entry.level >= LogLevel::Warning;
        });
        return result;
    }

    std::vector<Entry> entries()
    {
        const std::scoped_lock lock(m_mutex);
        return m_entries;
    }

private:
    std::mutex m_mutex;
    std::vector<Entry> m_entries;
};

InstanceDesc testDesc(bool validation)
{
    InstanceDesc desc;
    desc.applicationName = "p3d_rhi_vulkan_tests";
    desc.applicationVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    desc.enableValidation = validation;
    return desc;
}

std::string describe(const std::vector<Entry>& entries)
{
    std::string text;
    for (const Entry& entry : entries) {
        text += entry.message;
        text += '\n';
    }
    return text;
}

} // namespace

TEST(VulkanInstanceTest, CreatesVulkan13InstanceWithoutValidationMessages)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        {
            const auto instance = Instance::create(testDesc(true));
            ASSERT_NE(instance, nullptr);
            EXPECT_NE(instance->handle(), VK_NULL_HANDLE);
            EXPECT_GE(instance->loaderVersion(), p3d::rhi::vk::kRequiredApiVersion);
            EXPECT_TRUE(instance->validationEnabled())
                << "VK_LAYER_KHRONOS_validation is required to run this test";
        }
        // 破棄までの Validation Layer の警告・エラーがゼロであること
        const std::vector<Entry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
}

TEST(VulkanInstanceTest, RoutesDebugUtilsMessagesToLog)
{
    LogCapture capture;
    const LogSession session(capture.config());
    const auto instance = Instance::create(testDesc(true));
    if (!instance->validationEnabled()) {
        GTEST_SKIP() << "VK_LAYER_KHRONOS_validation is not installed";
    }

    // messenger にメッセージを直接送り、ログに届くことを確かめる
    VkDebugUtilsMessengerCallbackDataEXT data{};
    data.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CALLBACK_DATA_EXT;
    data.pMessageIdName = "p3d-test-id";
    data.pMessage = "injected message";
    vkSubmitDebugUtilsMessageEXT(instance->handle(),
                                 VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT,
                                 VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT,
                                 &data);

    const std::vector<Entry> problems = capture.vulkanProblems();
    ASSERT_EQ(problems.size(), 1U) << describe(problems);
    EXPECT_EQ(problems[0].level, LogLevel::Warning);
    EXPECT_EQ(problems[0].message, "[validation] p3d-test-id: injected message");
}

TEST(VulkanInstanceTest, CreatesInstanceWithoutValidation)
{
    LogCapture capture;
    const LogSession session(capture.config());
    const auto instance = Instance::create(testDesc(false));
    EXPECT_NE(instance->handle(), VK_NULL_HANDLE);
    EXPECT_FALSE(instance->validationEnabled());
}
