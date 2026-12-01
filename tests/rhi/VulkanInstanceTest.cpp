// Vulkan の instance（#20）。実際のローダーとドライバを使うので gpu ラベル（CI では実行しない）

#include "core/Log.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Instance.h"

#include <gtest/gtest.h>

#include <vector>

namespace {

using p3d::core::LogLevel;
using p3d::core::LogSession;
using p3d::rhi::vk::Instance;
using p3d::test::describe;
using p3d::test::LogCapture;
using p3d::test::LogEntry;

auto testDesc(bool validation)
{
    return p3d::test::testInstanceDesc(validation);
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
        const std::vector<LogEntry> problems = capture.vulkanProblems();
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

    const std::vector<LogEntry> problems = capture.vulkanProblems();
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
