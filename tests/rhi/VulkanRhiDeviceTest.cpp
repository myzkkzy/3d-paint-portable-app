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
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace {

using ppa3d::core::LogSession;
using ppa3d::rhi::BindGroupEntry;
using ppa3d::rhi::BindGroupLayoutEntry;
using ppa3d::rhi::BufferDesc;
using ppa3d::rhi::BufferHandle;
using ppa3d::rhi::BufferUsage;
using ppa3d::rhi::Format;
using ppa3d::rhi::GpuMemoryStatus;
using ppa3d::rhi::MemoryUsage;
using ppa3d::rhi::ReadbackHandle;
using ppa3d::rhi::ReadbackStatus;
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

TEST(VulkanRhiDeviceTest, ReportsGpuMemoryUsageAndBudget)
{
    // GPU メモリの使用量と使える量（#102、ADR-066）。テクスチャを作ると増え、壊すと減る。
    // CPU 型のデバイス（CI の lavapipe）は、使用量にシステム全体のメモリの使用量を返す。
    // 並列に動くほかのテストのプロセスで増減するので、増え方・減り方は比べない（#227）
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        ppa3d::rhi::Device& rhi = *device;

        const bool usage_is_system_wide = device->gpu().type == VK_PHYSICAL_DEVICE_TYPE_CPU;

        const GpuMemoryStatus before = rhi.memoryStatus();
        EXPECT_GT(before.usedBytes, 0U);
        EXPECT_GT(before.budgetBytes, 0U);
        EXPECT_EQ(before.budgetFromDriver, device->memoryBudgetEnabled());
        EXPECT_EQ(before.allocationFailures, 0U);

        // 256 MiB。VMA のブロックに入らない大きさなので、そのまま使用量に表れる
        constexpr std::uint32_t kLargeSize = 8192;
        constexpr std::uint64_t kLargeBytes = std::uint64_t{kLargeSize} * kLargeSize * 4;
        const auto texture = rhi.createTexture(TextureDesc{.width = kLargeSize,
                                                           .height = kLargeSize,
                                                           .format = Format::R8G8B8A8Unorm,
                                                           .usage = TextureUsage::Sampled,
                                                           .name = "Large texture"});
        ASSERT_TRUE(texture.valid());
        const GpuMemoryStatus with_texture = rhi.memoryStatus();
        EXPECT_GT(with_texture.usedBytes, 0U);
        // ドライバの数え方で多少ずれるので、4 分の 3 以上増えればよい
        if (!usage_is_system_wide) {
            EXPECT_GE(with_texture.usedBytes, before.usedBytes + ((kLargeBytes * 3) / 4))
                << before.usedBytes << " -> " << with_texture.usedBytes;
        }

        rhi.destroyTexture(texture);
        const GpuMemoryStatus after = rhi.memoryStatus();
        EXPECT_GT(after.usedBytes, 0U);
        if (!usage_is_system_wide) {
            EXPECT_LE(after.usedBytes + ((kLargeBytes * 3) / 4), with_texture.usedBytes)
                << with_texture.usedBytes << " -> " << after.usedBytes;
        }
        EXPECT_EQ(after.allocationFailures, 0U);
    }
    const std::vector<LogEntry> problems = unexpectedProblems(capture);
    EXPECT_TRUE(problems.empty()) << describe(problems);
}

TEST(VulkanRhiDeviceTest, LimitedGpuMemoryFailsWithoutCrashing)
{
    // GPU 側のメモリを 64 MiB に制限する（--gpu-memory-limit。#102、ADR-066）。
    // 256 MiB のテクスチャは作れず、無効なハンドルと失敗の回数になる。
    // 外部 GPU では、CPU 側のメモリに置いて作れることがある
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        constexpr std::uint64_t kLimit = std::uint64_t{64} << 20U;
        const auto device = Device::create(*instance,
                                           DeviceDesc{.gpuIndex = std::nullopt,
                                                      .frameTiming = false,
                                                      .memoryLimitBytes = kLimit});
        ppa3d::rhi::Device& rhi = *device;
        EXPECT_LE(rhi.memoryStatus().budgetBytes, kLimit * 2); // ヒープごとの制限の合計

        constexpr std::uint32_t kLargeSize = 8192;
        const auto texture = rhi.createTexture(TextureDesc{.width = kLargeSize,
                                                           .height = kLargeSize,
                                                           .format = Format::R8G8B8A8Unorm,
                                                           .usage = TextureUsage::Sampled,
                                                           .name = "Too large texture"});
        const GpuMemoryStatus status = rhi.memoryStatus();
        EXPECT_EQ(status.allocationFailures, texture.valid() ? 0U : 1U);
        if (texture.valid()) {
            rhi.destroyTexture(texture);
        } else {
            EXPECT_FALSE(capture.find("Failed to create texture Too large texture").empty());
        }

        // 小さいものは作れる
        constexpr std::uint32_t kSmallSize = 256;
        const auto small = rhi.createTexture(TextureDesc{.width = kSmallSize,
                                                         .height = kSmallSize,
                                                         .format = Format::R8G8B8A8Unorm,
                                                         .usage = TextureUsage::Sampled,
                                                         .name = "Small texture"});
        EXPECT_TRUE(small.valid());
    }
    std::vector<LogEntry> problems = unexpectedProblems(capture);
    std::erase_if(problems, [](const LogEntry& entry) {
        return entry.message.find("Failed to create texture Too large texture")
               != std::string::npos;
    });
    EXPECT_TRUE(problems.empty()) << describe(problems);
}

TEST(VulkanRhiDeviceTest, ReadsBackATextureWithoutWaiting)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const auto instance = Instance::create(ppa3d::test::testInstanceDesc(true));
        const auto device = Device::create(*instance, DeviceDesc{});
        ppa3d::rhi::Device& rhi = *device;

        // 縦横の大きさが違うテクスチャに、すべて違う値を送って読み戻す
        constexpr std::uint32_t kWidth = 8;
        constexpr std::uint32_t kHeight = 4;
        const auto texture = rhi.createTexture(
            TextureDesc{.width = kWidth,
                        .height = kHeight,
                        .format = Format::R8G8B8A8Srgb,
                        .usage = TextureUsage::Sampled | TextureUsage::TransferSource,
                        .name = "Readback source"});
        ASSERT_TRUE(texture.valid());
        std::vector<std::byte> sent(std::size_t{kWidth} * kHeight * 4);
        for (std::size_t i = 0; i < sent.size(); ++i) {
            sent.at(i) = static_cast<std::byte>(i);
        }
        ASSERT_TRUE(rhi.uploadTexture(texture, sent));

        // 2 回続けて読める（1 回目の後も、シェーダーから読める状態に戻っている）
        for (int i = 0; i < 2; ++i) {
            const ReadbackHandle readback = rhi.beginReadback(texture);
            ASSERT_TRUE(readback.valid());
            while (rhi.readbackStatus(readback) == ReadbackStatus::Pending) {
                std::this_thread::yield();
            }
            ASSERT_EQ(rhi.readbackStatus(readback), ReadbackStatus::Ready);
            std::vector<std::byte> received(sent.size());
            EXPECT_TRUE(rhi.copyReadback(readback, received));
            EXPECT_EQ(received, sent);
            rhi.destroyReadback(readback);
            EXPECT_EQ(rhi.readbackStatus(readback), ReadbackStatus::Failed); // 破棄したハンドル
        }
        EXPECT_FALSE(rhi.beginReadback(ppa3d::rhi::TextureHandle{}).valid());

        // 終わるのを待たずに破棄してよい。残した読み戻しは Device の破棄で片付く
        rhi.destroyReadback(rhi.beginReadback(texture));
        EXPECT_TRUE(rhi.beginReadback(texture).valid());
    }
    const std::vector<LogEntry> problems = unexpectedProblems(capture);
    EXPECT_TRUE(problems.empty()) << describe(problems);
}
