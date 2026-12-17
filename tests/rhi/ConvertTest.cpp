// rhi の型と Vulkan の型の変換（#36、ADR-030）。Vulkan を呼ばないので GPU の無い CI でも実行する

#include "rhi/vulkan/Convert.h"
#include "rhi/Types.h"
#include "rhi/vulkan/Buffer.h"

#include <gtest/gtest.h>

#include <array>

namespace {

using ppa3d::rhi::BufferUsage;
using ppa3d::rhi::Format;
using ppa3d::rhi::ShaderStage;
using ppa3d::rhi::vk::fromVkFormat;
using ppa3d::rhi::vk::toVkBufferUsage;
using ppa3d::rhi::vk::toVkFormat;
using ppa3d::rhi::vk::toVkShaderStages;

} // namespace

TEST(ConvertTest, FormatsRoundTrip)
{
    constexpr std::array kFormats{
        Format::R8G8B8A8Unorm,
        Format::R8G8B8A8Srgb,
        Format::B8G8R8A8Unorm,
        Format::B8G8R8A8Srgb,
        Format::R16G16Float,
        Format::R16G16B16A16Float,
        Format::R32G32Float,
        Format::R32G32B32Float,
        Format::R32G32B32A32Float,
        Format::D16Unorm,
        Format::X8D24UnormPack32,
        Format::D32Float,
    };
    for (const Format format : kFormats) {
        const VkFormat vk_format = toVkFormat(format);
        EXPECT_NE(vk_format, VK_FORMAT_UNDEFINED);
        EXPECT_EQ(fromVkFormat(vk_format), format);
    }
    EXPECT_EQ(toVkFormat(Format::Undefined), VK_FORMAT_UNDEFINED);
    EXPECT_EQ(fromVkFormat(VK_FORMAT_R16G16B16A16_UNORM), Format::Undefined);
}

TEST(ConvertTest, SwapchainAndDepthFormatsMapToVulkan)
{
    EXPECT_EQ(toVkFormat(Format::B8G8R8A8Srgb), VK_FORMAT_B8G8R8A8_SRGB);
    EXPECT_EQ(toVkFormat(Format::D32Float), VK_FORMAT_D32_SFLOAT);
    EXPECT_EQ(toVkFormat(Format::R32G32B32Float), VK_FORMAT_R32G32B32_SFLOAT);
}

TEST(ConvertTest, FlagsAreCombined)
{
    EXPECT_EQ(toVkBufferUsage(BufferUsage::Vertex | BufferUsage::Index),
              static_cast<VkBufferUsageFlags>(VK_BUFFER_USAGE_VERTEX_BUFFER_BIT
                                              | VK_BUFFER_USAGE_INDEX_BUFFER_BIT));
    EXPECT_EQ(toVkBufferUsage(BufferUsage::None), 0U);
    EXPECT_EQ(toVkShaderStages(ShaderStage::Vertex | ShaderStage::Fragment),
              static_cast<VkShaderStageFlags>(VK_SHADER_STAGE_VERTEX_BIT
                                              | VK_SHADER_STAGE_FRAGMENT_BIT));
    EXPECT_TRUE(
        ppa3d::rhi::hasAny(ShaderStage::Vertex | ShaderStage::Fragment, ShaderStage::Fragment));
    EXPECT_FALSE(ppa3d::rhi::hasAny(ShaderStage::Vertex, ShaderStage::Fragment));
}

TEST(ConvertTest, MemoryUsageMapsToBufferMemory)
{
    using ppa3d::rhi::MemoryUsage;
    using ppa3d::rhi::vk::BufferMemory;
    using ppa3d::rhi::vk::toBufferMemory;
    EXPECT_EQ(toBufferMemory(MemoryUsage::Device), BufferMemory::Device);
    EXPECT_EQ(toBufferMemory(MemoryUsage::DeviceOnly), BufferMemory::DeviceOnly);
    EXPECT_EQ(toBufferMemory(MemoryUsage::HostVisible), BufferMemory::HostVisible);
    EXPECT_EQ(toBufferMemory(MemoryUsage::HostStorage), BufferMemory::HostStorage);
}
