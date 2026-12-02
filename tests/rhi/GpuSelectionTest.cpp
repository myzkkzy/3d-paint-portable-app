// GPU の選択の規則（#21）。Vulkan を呼ばないので GPU の無い CI でも実行する

#include "rhi/vulkan/GpuSelection.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using ppa3d::rhi::vk::chooseGpu;
using ppa3d::rhi::vk::GpuCandidate;

GpuCandidate gpu(std::uint32_t index, VkPhysicalDeviceType type, std::string reason = {})
{
    GpuCandidate candidate;
    candidate.index = index;
    candidate.name = "GPU " + std::to_string(index);
    candidate.type = type;
    candidate.unsupportedReason = std::move(reason);
    return candidate;
}

constexpr auto kDiscrete = VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
constexpr auto kIntegrated = VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
constexpr auto kCpu = VK_PHYSICAL_DEVICE_TYPE_CPU;

} // namespace

TEST(GpuSelection, ReturnsNothingWithoutCandidates)
{
    EXPECT_EQ(chooseGpu({}, std::nullopt), std::nullopt);
}

TEST(GpuSelection, PrefersDiscreteOverIntegrated)
{
    const std::vector candidates{gpu(0, kIntegrated), gpu(1, kDiscrete)};
    EXPECT_EQ(chooseGpu(candidates, std::nullopt), 1U);
}

TEST(GpuSelection, UsesIntegratedWhenDiscreteIsUnsupported)
{
    const std::vector candidates{gpu(0, kDiscrete, "supports only Vulkan 1.2.0"),
                                 gpu(1, kIntegrated)};
    EXPECT_EQ(chooseGpu(candidates, std::nullopt), 1U);
}

TEST(GpuSelection, ReturnsNothingWhenAllAreUnsupported)
{
    const std::vector candidates{gpu(0, kDiscrete, "a"), gpu(1, kIntegrated, "b")};
    EXPECT_EQ(chooseGpu(candidates, std::nullopt), std::nullopt);
}

TEST(GpuSelection, PrefersLowerIndexWhenPriorityIsEqual)
{
    const std::vector candidates{gpu(0, kDiscrete), gpu(1, kDiscrete)};
    EXPECT_EQ(chooseGpu(candidates, std::nullopt), 0U);
}

TEST(GpuSelection, PrefersNativeDriverOverDozen)
{
    GpuCandidate dozen = gpu(0, kDiscrete);
    dozen.driverId = VK_DRIVER_ID_MESA_DOZEN;
    const std::vector candidates{dozen, gpu(1, kCpu)};
    EXPECT_EQ(chooseGpu(candidates, std::nullopt), 1U);
}

TEST(GpuSelection, UsesRequestedGpu)
{
    const std::vector candidates{gpu(0, kDiscrete), gpu(1, kIntegrated)};
    EXPECT_EQ(chooseGpu(candidates, 1U), 1U);
}

TEST(GpuSelection, FallsBackWhenRequestedGpuIsUnsupported)
{
    const std::vector candidates{gpu(0, kDiscrete), gpu(1, kIntegrated, "no presentation")};
    EXPECT_EQ(chooseGpu(candidates, 1U), 0U);
}

TEST(GpuSelection, FallsBackWhenRequestedGpuDoesNotExist)
{
    const std::vector candidates{gpu(0, kIntegrated), gpu(1, kDiscrete)};
    EXPECT_EQ(chooseGpu(candidates, 7U), 1U);
}
