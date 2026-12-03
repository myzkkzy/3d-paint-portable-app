// vk::Device の rhi::Device としての動き（#36、ADR-030）。
//   ハンドルでリソースを作る・書く・壊すこと、古いハンドルや合わない指定は無視されてログに出ることを確かめる。
//   実際の GPU を使うので gpu ラベル（CI では lavapipe で実行する。ADR-031）

#include "core/Log.h"
#include "rhi/Device.h"
#include "rhi/Handle.h"
#include "rhi/Types.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace {

using ppa3d::core::LogSession;
using ppa3d::rhi::BindGroupEntry;
using ppa3d::rhi::BindGroupLayoutEntry;
using ppa3d::rhi::BufferDesc;
using ppa3d::rhi::BufferHandle;
using ppa3d::rhi::BufferUsage;
using ppa3d::rhi::Format;
using ppa3d::rhi::MemoryUsage;
using ppa3d::rhi::ShaderStage;
using ppa3d::rhi::TextureDesc;
using ppa3d::rhi::TextureUsage;
using ppa3d::rhi::vk::Device;
using ppa3d::rhi::vk::DeviceDesc;
using ppa3d::rhi::vk::Instance;
using ppa3d::test::describe;
using ppa3d::test::LogCapture;
using ppa3d::test::LogEntry;

constexpr std::array<std::byte, 16> kData{};

/// 想定どおりのエラー（無効なハンドル・合わない指定）を除いた、分類 "vulkan" の警告・エラー
std::vector<LogEntry> unexpectedProblems(LogCapture& capture)
{
    std::vector<LogEntry> problems = capture.vulkanProblems();
    std::erase_if(problems, [](const LogEntry& entry) {
        return entry.message.find("handle is invalid or destroyed") != std::string::npos
               || entry.message.find("is not SPIR-V") != std::string::npos
               || entry.message.find("Failed to load shader") != std::string::npos
               || entry.message.find("do not match the layout") != std::string::npos;
    });
    return problems;
}

} // namespace

TEST(VulkanRhiDeviceTest, CreatesWritesAndDestroysResourcesByHandle)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        ppa3d::rhi::Device& rhi = *device; // 抽象の窓口だけを使う

        EXPECT_NE(rhi.depthTargetFormat(), Format::Undefined);

        const BufferHandle uniform = rhi.createBuffer(BufferDesc{.size = kData.size(),
                                                                 .usage = BufferUsage::Uniform,
                                                                 .memory = MemoryUsage::HostVisible,
                                                                 .name = "Test uniform buffer"});
        ASSERT_TRUE(uniform.valid());
        EXPECT_TRUE(rhi.writeBuffer(uniform, kData, 0));

        const BufferHandle vertices = rhi.createBuffer(
            BufferDesc{.size = kData.size(),
                       .usage = BufferUsage::Vertex | BufferUsage::Index,
                       .memory = MemoryUsage::DeviceOnly,
                       .name = "Test vertex buffer"});
        ASSERT_TRUE(vertices.valid());
        EXPECT_TRUE(rhi.uploadBuffer(vertices, kData, 0));

        constexpr std::uint32_t kTextureSize = 2;
        const auto texture = rhi.createTexture(TextureDesc{.width = kTextureSize,
                                                           .height = kTextureSize,
                                                           .format = Format::R8G8B8A8Srgb,
                                                           .usage = TextureUsage::Sampled,
                                                           .name = "Test texture"});
        ASSERT_TRUE(texture.valid());
        EXPECT_TRUE(rhi.uploadTexture(texture, kData)); // 2 × 2 × 4 バイト

        const std::array layout_entries{
            BindGroupLayoutEntry{.binding = 0,
                                 .stages = ShaderStage::Vertex | ShaderStage::Fragment},
        };
        const auto layout = rhi.createBindGroupLayout(layout_entries, "Test layout");
        ASSERT_TRUE(layout.valid());
        const std::array group_entries{BindGroupEntry{.binding = 0, .buffer = uniform}};
        const auto group = rhi.createBindGroup(layout, group_entries, "Test bind group");
        EXPECT_TRUE(group.valid());

        const auto shader = rhi.loadShader(std::filesystem::path(PPA3D_SHADER_DIR)
                                           / "mesh.vert.spv");
        EXPECT_TRUE(shader.valid());

        // 合わない指定は無効なハンドル
        EXPECT_FALSE(rhi.createBindGroup(layout, {}, "Empty bind group").valid());
        const std::array<std::uint32_t, 1> not_spirv{0x12345678U};
        EXPECT_FALSE(rhi.createShader(not_spirv, "Not SPIR-V").valid());
        EXPECT_FALSE(
            rhi.loadShader(std::filesystem::path(PPA3D_SHADER_DIR) / "missing.spv").valid());

        // 壊したハンドルは使えない（同じ番号を使い回しても古いハンドルでは見つからない）
        ASSERT_TRUE(rhi.waitIdle());
        rhi.destroyBindGroup(group);
        rhi.destroyBuffer(uniform);
        EXPECT_FALSE(rhi.writeBuffer(uniform, kData, 0));
        const BufferHandle reused = rhi.createBuffer(BufferDesc{.size = kData.size(),
                                                                .usage = BufferUsage::Uniform,
                                                                .memory = MemoryUsage::HostVisible,
                                                                .name = "Reused buffer"});
        ASSERT_TRUE(reused.valid());
        EXPECT_EQ(reused.index, uniform.index);
        EXPECT_FALSE(rhi.writeBuffer(uniform, kData, 0));
        EXPECT_TRUE(rhi.writeBuffer(reused, kData, 0));
        EXPECT_EQ(device->buffer(uniform), nullptr);
        EXPECT_NE(device->buffer(reused), nullptr);

        // 残りのリソース（vertices・texture・layout・shader・reused）は Device の破棄で一緒に破棄される
        EXPECT_FALSE(capture.find("handle is invalid or destroyed").empty());
    }
    // Validation Layer の警告・エラーがゼロであること（破棄の順序も含む）
    const std::vector<LogEntry> problems = unexpectedProblems(capture);
    EXPECT_TRUE(problems.empty()) << describe(problems);
}
