// GPU の選択と device の作成（#21）。実際の GPU を使うので gpu ラベル（CI では lavapipe で実行する。ADR-031）

#include "core/Log.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <vector>

namespace {

using ppa3d::core::LogSession;
using ppa3d::rhi::vk::Device;
using ppa3d::rhi::vk::DeviceDesc;
using ppa3d::rhi::vk::Instance;
using ppa3d::test::describe;
using ppa3d::test::LogCapture;
using ppa3d::test::LogEntry;

} // namespace

TEST(VulkanDeviceTest, CreatesDeviceWithoutValidationMessages)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        {
            const auto device = Device::create(*instance, DeviceDesc{});
            ASSERT_NE(device, nullptr);
            EXPECT_NE(device->handle(), VK_NULL_HANDLE);
            EXPECT_NE(device->physicalDevice(), VK_NULL_HANDLE);
            EXPECT_NE(device->queue(), VK_NULL_HANDLE);
            EXPECT_FALSE(device->gpu().name.empty());
            EXPECT_GE(device->gpu().apiVersion, ppa3d::rhi::vk::kRequiredApiVersion);
        }
        // 作成から破棄までの Validation Layer の警告・エラーがゼロであること
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
}

TEST(VulkanDeviceTest, UsesRequestedGpu)
{
    LogCapture capture;
    const LogSession session(capture.config());
    const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
    const std::uint32_t chosen = Device::create(*instance, DeviceDesc{})->gpu().index;

    DeviceDesc desc;
    desc.gpuIndex = chosen;
    const auto device = Device::create(*instance, desc);
    EXPECT_EQ(device->gpu().index, chosen);
    EXPECT_TRUE(capture.find("cannot be used").empty());
}

TEST(VulkanDeviceTest, FallsBackWhenRequestedGpuDoesNotExist)
{
    LogCapture capture;
    const LogSession session(capture.config());
    const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));

    DeviceDesc desc;
    desc.gpuIndex = std::numeric_limits<std::uint32_t>::max();
    const auto device = Device::create(*instance, desc);
    EXPECT_NE(device->handle(), VK_NULL_HANDLE);
    EXPECT_EQ(capture.find("cannot be used").size(), 1U);
}
