// バッファ・テクスチャの作成と、GPU への転送（#29、ADR-023）。
// 送った中身をテスト側で読み戻して比べる。実際の GPU を使うので gpu ラベル（CI では lavapipe で実行する。ADR-031）

#include "core/Log.h"
#include "rhi/VulkanTestSupport.h"
#include "rhi/vulkan/Buffer.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"
#include "rhi/vulkan/Texture.h"
#include "rhi/vulkan/Uploader.h"
#include "rhi/vulkan/Vma.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using ppa3d::core::LogSession;
using ppa3d::rhi::vk::Buffer;
using ppa3d::rhi::vk::BufferDesc;
using ppa3d::rhi::vk::BufferMemory;
using ppa3d::rhi::vk::Device;
using ppa3d::rhi::vk::DeviceDesc;
using ppa3d::rhi::vk::Instance;
using ppa3d::rhi::vk::Texture;
using ppa3d::rhi::vk::TextureDesc;
using ppa3d::rhi::vk::Uploader;
using ppa3d::test::describe;
using ppa3d::test::LogCapture;
using ppa3d::test::LogEntry;

constexpr std::uint64_t kNoTimeout = std::numeric_limits<std::uint64_t>::max();

void check(VkResult result, std::string_view what)
{
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::string(what) + " failed");
    }
}

/// pattern でバイトごとに足す数（どこかがずれたら値が変わる）
constexpr std::size_t kPatternStep = 7;

/// seed から kPatternStep ずつ増えるバイトの並び
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
std::vector<std::byte> pattern(std::size_t size, std::uint8_t seed)
{
    std::vector<std::byte> bytes(size);
    for (std::size_t i = 0; i < size; ++i) {
        bytes.at(i) = static_cast<std::byte>(static_cast<std::uint8_t>((i * kPatternStep) + seed));
    }
    return bytes;
}

/// 作れなかったら例外（テストの失敗）にして、中身を取り出す
template<class T>
T require(std::optional<T> value, std::string_view what)
{
    if (!value) {
        throw std::runtime_error(std::string(what) + " failed");
    }
    return std::move(*value);
}

/// 読み戻し用のバッファを、例外で抜けても破棄する
class BufferGuard
{
public:
    BufferGuard(VmaAllocator allocator, VkBuffer buffer, VmaAllocation allocation)
        : m_allocator(allocator)
        , m_buffer(buffer)
        , m_allocation(allocation)
    {}
    ~BufferGuard() { vmaDestroyBuffer(m_allocator, m_buffer, m_allocation); }

    BufferGuard(const BufferGuard&) = delete;
    BufferGuard& operator=(const BufferGuard&) = delete;
    BufferGuard(BufferGuard&&) = delete;
    BufferGuard& operator=(BufferGuard&&) = delete;

private:
    VmaAllocator m_allocator;
    VkBuffer m_buffer;
    VmaAllocation m_allocation;
};

/// GPU のバッファ・テクスチャの中身を CPU に読み戻す（テスト専用。fence で待つ）
class Readback
{
public:
    explicit Readback(const Device& device)
        : m_device(&device)
    {
        VkCommandPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool_info.queueFamilyIndex = device.queueFamily();
        check(vkCreateCommandPool(device.handle(), &pool_info, nullptr, &m_commandPool),
              "vkCreateCommandPool");
        VkCommandBufferAllocateInfo command_info{};
        command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        command_info.commandPool = m_commandPool;
        command_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        command_info.commandBufferCount = 1;
        check(vkAllocateCommandBuffers(device.handle(), &command_info, &m_commandBuffer),
              "vkAllocateCommandBuffers");
        VkFenceCreateInfo fence_info{};
        fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        check(vkCreateFence(device.handle(), &fence_info, nullptr, &m_fence), "vkCreateFence");
    }

    ~Readback()
    {
        vkDestroyFence(m_device->handle(), m_fence, nullptr);
        vkDestroyCommandPool(m_device->handle(), m_commandPool, nullptr);
    }

    Readback(const Readback&) = delete;
    Readback& operator=(const Readback&) = delete;
    Readback(Readback&&) = delete;
    Readback& operator=(Readback&&) = delete;

    /// buffer（TRANSFER_SRC 付き）の全体
    std::vector<std::byte> read(const Buffer& buffer)
    {
        return run(buffer.size(), [&](VkCommandBuffer command_buffer, VkBuffer target) {
            VkBufferCopy region{};
            region.size = buffer.size();
            vkCmdCopyBuffer(command_buffer, buffer.handle(), target, 1, &region);
        });
    }

    /// texture（TRANSFER_SRC 付き。Uploader で送った後の SHADER_READ_ONLY_OPTIMAL）の全体
    std::vector<std::byte> read(const Texture& texture)
    {
        return run(texture.byteSize(), [&](VkCommandBuffer command_buffer, VkBuffer target) {
            VkImageMemoryBarrier2 barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = texture.handle();
            barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            barrier.subresourceRange.levelCount = 1;
            barrier.subresourceRange.layerCount = 1;
            barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
            barrier.srcAccessMask = VK_ACCESS_2_NONE;
            barrier.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
            barrier.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
            VkDependencyInfo dependency{};
            dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
            dependency.imageMemoryBarrierCount = 1;
            dependency.pImageMemoryBarriers = &barrier;
            vkCmdPipelineBarrier2(command_buffer, &dependency);

            VkBufferImageCopy region{};
            region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            region.imageSubresource.layerCount = 1;
            region.imageExtent = VkExtent3D{.width = texture.width(),
                                            .height = texture.height(),
                                            .depth = 1};
            vkCmdCopyImageToBuffer(command_buffer,
                                   texture.handle(),
                                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                   target,
                                   1,
                                   &region);
        });
    }

private:
    template<class Record>
    std::vector<std::byte> run(VkDeviceSize size, Record record)
    {
        VkBufferCreateInfo buffer_info{};
        buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer_info.size = size;
        buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VmaAllocationCreateInfo alloc_info{};
        alloc_info.usage = VMA_MEMORY_USAGE_AUTO;
        alloc_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
                           | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VkBuffer target = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        check(vmaCreateBuffer(m_device->allocator(),
                              &buffer_info,
                              &alloc_info,
                              &target,
                              &allocation,
                              nullptr),
              "vmaCreateBuffer");
        const BufferGuard guard(m_device->allocator(), target, allocation);

        check(vkResetCommandPool(m_device->handle(), m_commandPool, 0), "vkResetCommandPool");
        VkCommandBufferBeginInfo begin_info{};
        begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(m_commandBuffer, &begin_info), "vkBeginCommandBuffer");
        record(m_commandBuffer, target);
        VkMemoryBarrier2 to_host{};
        to_host.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        to_host.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        to_host.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        to_host.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
        to_host.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
        VkDependencyInfo dependency{};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &to_host;
        vkCmdPipelineBarrier2(m_commandBuffer, &dependency);
        check(vkEndCommandBuffer(m_commandBuffer), "vkEndCommandBuffer");

        VkCommandBufferSubmitInfo command_info{};
        command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        command_info.commandBuffer = m_commandBuffer;
        VkSubmitInfo2 submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &command_info;
        check(vkResetFences(m_device->handle(), 1, &m_fence), "vkResetFences");
        check(vkQueueSubmit2(m_device->queue(), 1, &submit, m_fence), "vkQueueSubmit2");
        check(vkWaitForFences(m_device->handle(), 1, &m_fence, VK_TRUE, kNoTimeout),
              "vkWaitForFences");

        std::vector<std::byte> bytes(size);
        check(vmaCopyAllocationToMemory(m_device->allocator(), allocation, 0, bytes.data(), size),
              "vmaCopyAllocationToMemory");
        return bytes;
    }

    const Device* m_device = nullptr;
    VkCommandPool m_commandPool = VK_NULL_HANDLE;
    VkCommandBuffer m_commandBuffer = VK_NULL_HANDLE;
    VkFence m_fence = VK_NULL_HANDLE;
};

/// Validation Layer を有効にした Instance と Device
struct Gpu
{
    std::unique_ptr<Instance> instance = Instance::create(ppa3d::test::testInstanceDesc(true));
    std::unique_ptr<Device> device = Device::create(*instance, DeviceDesc{});
};

constexpr VkDeviceSize kVertexBytes = 4096;
constexpr VkDeviceSize kIndexBytes = 600;
constexpr VkDeviceSize kBufferBytes = 1024;
constexpr VkDeviceSize kPartBytes = 100;
constexpr VkDeviceSize kPartOffset = 256;
/// 幅が 4 の倍数でない大きさ（行の隙間なしに並べたデータをそのまま写せるか）
constexpr std::uint32_t kTextureWidth = 17;
constexpr std::uint32_t kTextureHeight = 9;
constexpr VkDeviceSize kSmallBufferBytes = 64;
constexpr VkDeviceSize kChunkBytes = 16;

/// 幅が 4 の倍数でないテクスチャに 2 回送り、そのたびに読み戻して比べる
void expectTextureRoundTrip(const Device& device,
                            Uploader& uploader,
                            Readback& readback,
                            VkFormat format)
{
    const Texture texture
        = require(Texture::create(device,
                                  TextureDesc{.width = kTextureWidth,
                                              .height = kTextureHeight,
                                              .format = format,
                                              .usage = VK_IMAGE_USAGE_SAMPLED_BIT
                                                       | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                                              .name = "Test texture"}),
                  "Texture::create");
    EXPECT_NE(texture.view(), VK_NULL_HANDLE);
    const std::vector<std::byte> texels = pattern(texture.byteSize(), 1);
    ASSERT_TRUE(uploader.upload(texture, texels));
    EXPECT_EQ(readback.read(texture), texels);

    // 2 回目は前の中身を捨てて書き換える
    const std::vector<std::byte> again = pattern(texture.byteSize(), 2);
    ASSERT_TRUE(uploader.upload(texture, again));
    EXPECT_EQ(readback.read(texture), again);
}

} // namespace

TEST(VulkanUploadTest, UploadsVertexAndIndexBuffers)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const Gpu gpu;
        {
            Uploader uploader = require(Uploader::create(*gpu.device), "Uploader::create");
            Readback readback(*gpu.device);

            // CPU から直接書けるメモリがあれば使う（オンボード GPU ではほぼ必ずこちら）
            const std::vector<std::byte> vertices = pattern(kVertexBytes, 1);
            const Buffer vertex_buffer
                = require(Buffer::create(*gpu.device,
                                         BufferDesc{.size = vertices.size(),
                                                    .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT
                                                             | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                                    .name = "Test vertex buffer"}),
                          "Buffer::create");
            // どちらの経路を通ったか（GPU による。結果の確認用に表示する）
            std::cout << "[          ] " << gpu.device->gpu().name << ": vertex buffer is "
                      << (vertex_buffer.hostWritable() ? "host-writable (no staging)"
                                                       : "device-only (staging)")
                      << '\n';
            ASSERT_TRUE(uploader.upload(vertex_buffer, vertices));
            EXPECT_EQ(readback.read(vertex_buffer), vertices);

            const std::vector<std::byte> indices = pattern(kIndexBytes, 2);
            const Buffer index_buffer
                = require(Buffer::create(*gpu.device,
                                         BufferDesc{.size = indices.size(),
                                                    .usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT
                                                             | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                                    .name = "Test index buffer"}),
                          "Buffer::create");
            ASSERT_TRUE(uploader.upload(index_buffer, indices));
            EXPECT_EQ(readback.read(index_buffer), indices);
        }
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
}

TEST(VulkanUploadTest, UploadsBufferThroughStaging)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const Gpu gpu;
        {
            Uploader uploader = require(Uploader::create(*gpu.device), "Uploader::create");
            Readback readback(*gpu.device);

            const Buffer buffer
                = require(Buffer::create(*gpu.device,
                                         BufferDesc{.size = kBufferBytes,
                                                    .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT
                                                             | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                                    .memory = BufferMemory::DeviceOnly,
                                                    .name = "Test device-only buffer"}),
                          "Buffer::create");
            EXPECT_FALSE(buffer.hostWritable());

            // 全体を書いてから、途中の一部だけを書き換える
            std::vector<std::byte> expected = pattern(kBufferBytes, 3);
            ASSERT_TRUE(uploader.upload(buffer, expected));
            const std::vector<std::byte> part = pattern(kPartBytes, 4);
            ASSERT_TRUE(uploader.upload(buffer, part, kPartOffset));
            std::memcpy(&expected.at(kPartOffset), part.data(), part.size());
            EXPECT_EQ(readback.read(buffer), expected);
            EXPECT_EQ(capture.find("via staging").size(), 2U);
        }
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
}

TEST(VulkanUploadTest, WritesHostVisibleBufferDirectly)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const Gpu gpu;
        {
            Readback readback(*gpu.device);
            // 毎フレーム書き換える UBO と同じ作り方（#31、ADR-025）
            const Buffer buffer
                = require(Buffer::create(*gpu.device,
                                         BufferDesc{.size = kBufferBytes,
                                                    .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT
                                                             | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                                    .memory = BufferMemory::HostVisible,
                                                    .name = "Test host-visible buffer"}),
                          "Buffer::create");
            EXPECT_TRUE(buffer.hostWritable());

            // 全体を書いてから、途中の一部だけを書き換える（Uploader を通さない）
            std::vector<std::byte> expected = pattern(kBufferBytes, 1);
            ASSERT_TRUE(buffer.write(expected));
            const std::vector<std::byte> part = pattern(kPartBytes, 2);
            ASSERT_TRUE(buffer.write(part, kPartOffset));
            std::memcpy(&expected.at(kPartOffset), part.data(), part.size());
            EXPECT_EQ(readback.read(buffer), expected);

            // 範囲外は書かない
            EXPECT_FALSE(buffer.write(pattern(kBufferBytes + 1, 0)));
            EXPECT_FALSE(buffer.write(part, kBufferBytes - kPartBytes + 1));
            EXPECT_EQ(readback.read(buffer), expected);
        }
        // 範囲外の書き込みは Error のログだけで、Validation のメッセージは出ない
        for (const LogEntry& entry : capture.vulkanProblems()) {
            EXPECT_EQ(entry.message.find("Validation"), std::string::npos) << entry.message;
        }
    }
}

TEST(VulkanUploadTest, RefusesToWriteDeviceOnlyBuffer)
{
    LogCapture capture;
    const LogSession session(capture.config());
    const Gpu gpu;
    const Buffer buffer
        = require(Buffer::create(*gpu.device,
                                 BufferDesc{.size = kChunkBytes,
                                            .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                            .memory = BufferMemory::DeviceOnly,
                                            .name = "Device-only"}),
                  "Buffer::create");
    // CPU から書けないメモリには書かない（Uploader のステージングを使う）
    EXPECT_FALSE(buffer.write(pattern(kChunkBytes, 0)));
    for (const LogEntry& entry : capture.vulkanProblems()) {
        EXPECT_EQ(entry.message.find("Validation"), std::string::npos) << entry.message;
    }
}

TEST(VulkanUploadTest, UploadsTexture)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const Gpu gpu;
        {
            Uploader uploader = require(Uploader::create(*gpu.device), "Uploader::create");
            Readback readback(*gpu.device);

            expectTextureRoundTrip(*gpu.device, uploader, readback, VK_FORMAT_R8G8B8A8_SRGB);
            expectTextureRoundTrip(*gpu.device, uploader, readback, VK_FORMAT_R8_UNORM);
        }
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
}

TEST(VulkanUploadTest, RejectsInvalidRequests)
{
    LogCapture capture;
    const LogSession session(capture.config());
    const Gpu gpu;
    Uploader uploader = require(Uploader::create(*gpu.device), "Uploader::create");

    // 大きさ 0・対応していない形式は作らない
    EXPECT_FALSE(Buffer::create(*gpu.device, BufferDesc{.size = 0, .name = "Empty"}));
    EXPECT_FALSE(
        Texture::create(*gpu.device, TextureDesc{.width = 0, .height = 4, .name = "Empty"}));
    EXPECT_FALSE(Texture::create(*gpu.device,
                                 TextureDesc{.width = 4,
                                             .height = 4,
                                             .format = VK_FORMAT_R8G8B8_UNORM,
                                             .name = "Unsupported"}));

    const Buffer buffer
        = require(Buffer::create(*gpu.device,
                                 BufferDesc{.size = kSmallBufferBytes,
                                            .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                            .name = "Small"}),
                  "Buffer::create");
    const std::vector<std::byte> chunk = pattern(kChunkBytes, 0);
    EXPECT_FALSE(uploader.upload(buffer, pattern(kSmallBufferBytes + 1, 0))); // 大きすぎる
    // 途中から書くと 1 バイトはみ出す
    EXPECT_FALSE(uploader.upload(buffer, chunk, kSmallBufferBytes - kChunkBytes + 1));
    EXPECT_FALSE(uploader.upload(buffer, chunk, kSmallBufferBytes + 1));          // 始まりが範囲外
    EXPECT_FALSE(uploader.upload(buffer, {}));                                    // 空
    EXPECT_TRUE(uploader.upload(buffer, chunk, kSmallBufferBytes - kChunkBytes)); // ちょうど収まる

    const Texture texture = require(Texture::create(*gpu.device,
                                                    TextureDesc{.width = 4,
                                                                .height = 4,
                                                                .name = "Small"}),
                                    "Texture::create");
    EXPECT_FALSE(uploader.upload(texture, pattern(texture.byteSize() - 1, 0))); // 大きさが違う

    // 失敗は Error のログだけで、Validation のメッセージは出ない
    for (const LogEntry& entry : capture.vulkanProblems()) {
        EXPECT_EQ(entry.message.find("Validation"), std::string::npos) << entry.message;
    }
}

TEST(VulkanUploadTest, MovesOwnership)
{
    LogCapture capture;
    {
        const LogSession session(capture.config());
        const Gpu gpu;
        {
            Buffer first
                = require(Buffer::create(*gpu.device,
                                         BufferDesc{.size = kChunkBytes,
                                                    .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                                    .name = "Moved buffer"}),
                          "Buffer::create");
            const VkBuffer handle = first.handle();
            const Buffer moved = std::move(first);
            EXPECT_EQ(moved.handle(), handle);
            // NOLINTNEXTLINE(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
            EXPECT_EQ(first.handle(), VK_NULL_HANDLE);

            Texture texture = require(Texture::create(*gpu.device,
                                                      TextureDesc{.width = 2,
                                                                  .height = 2,
                                                                  .name = "Moved texture"}),
                                      "Texture::create");
            const Texture other = std::move(texture);
            EXPECT_NE(other.view(), VK_NULL_HANDLE);
            // NOLINTNEXTLINE(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
            EXPECT_EQ(texture.view(), VK_NULL_HANDLE);
        }
        // 二重に破棄していれば Validation のエラーが出る
        const std::vector<LogEntry> problems = capture.vulkanProblems();
        EXPECT_TRUE(problems.empty()) << describe(problems);
    }
}
