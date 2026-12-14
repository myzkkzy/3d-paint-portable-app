#pragma once

// GPU の選択と VkDevice・queue（#21、ADR-005）
//   必須の機能（Vulkan 1.3、dynamic rendering、synchronization2、VK_KHR_swapchain、
//   描画と表示を同じ queue family でできること）を満たす GPU から 1 つ選び、device を作る。
//   rhi::Device の実装でもある（#36、ADR-030）。ハンドルで作ったリソースは種類ごとのプールに持つ。

#include "rhi/Device.h"
#include "rhi/InitError.h"
#include "rhi/ResourcePool.h"
#include "rhi/vulkan/BindGroup.h"
#include "rhi/vulkan/Buffer.h"
#include "rhi/vulkan/GraphicsPipeline.h"
#include "rhi/vulkan/Sampler.h"
#include "rhi/vulkan/ShaderModule.h"
#include "rhi/vulkan/Texture.h"
#include "rhi/vulkan/TextureReadback.h"
#include "rhi/vulkan/Uploader.h"
#include "rhi/vulkan/Vma.h"

#include <volk.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace ppa3d::rhi::vk {

class Instance;

/// 選んだ GPU の情報（ログ・ステータスバー・バージョン情報の表示用）
struct GpuInfo
{
    /// vkEnumeratePhysicalDevices での番号（--gpu で指定する番号）
    std::uint32_t index = 0;
    std::string name;
    VkPhysicalDeviceType type = VK_PHYSICAL_DEVICE_TYPE_OTHER;
    /// GPU が対応している Vulkan のバージョン（VK_MAKE_API_VERSION の形）
    std::uint32_t apiVersion = 0;
    /// ドライバの名前と版（VkPhysicalDeviceDriverProperties。例："NVIDIA"、"581.57"）
    std::string driverName;
    std::string driverInfo;
    /// ドライバの種類（VkPhysicalDeviceDriverProperties::driverID。不明なら 0）
    VkDriverId driverId = static_cast<VkDriverId>(0);
    /// 作れるテクスチャの幅・高さの最大（VkPhysicalDeviceLimits::maxImageDimension2D）
    std::uint32_t maxImageDimension2D = 0;
};

struct DeviceDesc
{
    /// 使う GPU の番号（--gpu）。無い・範囲外・非対応なら自動で選ぶ
    std::optional<std::uint32_t> gpuIndex;
    /// フレームの GPU の処理を測れるようにする（#87）。GPU が対応していなければ、Warning を出して測らない
    bool frameTiming = false;
    /// GPU 側のメモリ（DEVICE_LOCAL のヒープ）を、ヒープごとにこの大きさ（バイト）までしか使わない。0 なら制限しない。
    /// GPU メモリが少ない GPU での動きを確かめるためのもの（--gpu-memory-limit。#102、ADR-066）
    std::uint64_t memoryLimitBytes = 0;
};

/// VkDevice と描画・表示用の queue、GPU メモリの allocator（VMA）を持つ（RAII）。
/// Instance より先に破棄すること。破棄時は GPU の処理の完了を待ってから、
/// ハンドルで作ったリソース → allocator → device の順に破棄する
class Device final : public rhi::Device
{
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// 失敗したら InitError（NoSuitableGpu / DeviceCreateFailed）を投げる
    [[nodiscard]] static std::unique_ptr<Device> create(const Instance& instance,
                                                        const DeviceDesc& desc);

    explicit Device(Key /*key*/) {}
    ~Device() override;

    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
    Device(Device&&) = delete;
    Device& operator=(Device&&) = delete;

    [[nodiscard]] VkDevice handle() const noexcept { return m_device; }
    [[nodiscard]] VkPhysicalDevice physicalDevice() const noexcept { return m_physicalDevice; }

    /// 描画と表示の両方に使う queue
    [[nodiscard]] VkQueue queue() const noexcept { return m_queue; }
    [[nodiscard]] std::uint32_t queueFamily() const noexcept { return m_queueFamily; }

    [[nodiscard]] const GpuInfo& gpu() const noexcept { return m_gpu; }

    /// フレームの GPU の処理を測れるか（DeviceDesc::frameTiming を指定し、GPU が対応している）
    [[nodiscard]] bool frameTimingEnabled() const noexcept { return m_frameTiming; }

    /// 深度バッファの形式（#30、ADR-024）。深度の描画先にでき、シェーダーから読める形式
    [[nodiscard]] VkFormat depthFormat() const noexcept { return m_depthFormat; }

    /// 異方性フィルタで読む点の数の上限。GPU が対応していなければ 1（ADR-052）
    [[nodiscard]] float maxSamplerAnisotropy() const noexcept { return m_maxSamplerAnisotropy; }

    /// GPU メモリの allocator（VMA。#28）。確保したものは Device より先に解放すること
    [[nodiscard]] VmaAllocator allocator() const noexcept { return m_allocator; }

    /// Vulkan のオブジェクトに名前を付ける（RenderDoc や Validation のメッセージに出る）。
    /// debug utils が無効なときは何もしない。lavapipe では VkSurfaceKHR に名前を付けない
    /// （Mesa の vkSetDebugUtilsObjectNameEXT がインスタンスのオブジェクトでクラッシュするため。#68）
    void setObjectName(VkObjectType type, std::uint64_t handle, std::string_view name) const;

    template<class Handle>
    void setObjectName(VkObjectType type, Handle handle, std::string_view name) const
    {
        // Vulkan のハンドルは 64bit 環境ではすべてポインタ型。debug utils には整数で渡す
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        setObjectName(type, reinterpret_cast<std::uint64_t>(handle), name);
    }

    // rhi::Device（#36、ADR-030。実装は DeviceResources.cpp）

    [[nodiscard]] BufferHandle createBuffer(const rhi::BufferDesc& desc) override;
    void destroyBuffer(BufferHandle buffer) override;
    [[nodiscard]] bool writeBuffer(BufferHandle buffer,
                                   std::span<const std::byte> data,
                                   std::uint64_t offset) override;
    [[nodiscard]] bool uploadBuffer(BufferHandle buffer,
                                    std::span<const std::byte> data,
                                    std::uint64_t offset) override;

    [[nodiscard]] TextureHandle createTexture(const rhi::TextureDesc& desc) override;
    void destroyTexture(TextureHandle texture) override;
    [[nodiscard]] bool uploadTexture(TextureHandle texture,
                                     std::span<const std::byte> data) override;
    [[nodiscard]] std::uint32_t maxTextureDimension() const noexcept override;
    [[nodiscard]] Format depthTextureFormat() const noexcept override;
    [[nodiscard]] ReadbackHandle beginReadback(TextureHandle texture) override;
    [[nodiscard]] ReadbackStatus readbackStatus(ReadbackHandle readback) override;
    [[nodiscard]] bool copyReadback(ReadbackHandle readback, std::span<std::byte> out) override;
    void destroyReadback(ReadbackHandle readback) override;
    [[nodiscard]] SamplerHandle createSampler(const rhi::SamplerDesc& desc) override;
    void destroySampler(SamplerHandle sampler) override;

    [[nodiscard]] ShaderHandle createShader(std::span<const std::uint32_t> spirv,
                                            std::string_view name) override;
    [[nodiscard]] ShaderHandle loadShader(const std::filesystem::path& path) override;
    void destroyShader(ShaderHandle shader) override;

    [[nodiscard]] BindGroupLayoutHandle createBindGroupLayout(
        std::span<const BindGroupLayoutEntry> entries, std::string_view name) override;
    void destroyBindGroupLayout(BindGroupLayoutHandle layout) override;
    [[nodiscard]] BindGroupHandle createBindGroup(BindGroupLayoutHandle layout,
                                                  std::span<const BindGroupEntry> entries,
                                                  std::string_view name) override;
    void destroyBindGroup(BindGroupHandle group) override;

    [[nodiscard]] PipelineHandle createGraphicsPipeline(
        const rhi::GraphicsPipelineDesc& desc) override;
    void destroyPipeline(PipelineHandle pipeline) override;

    [[nodiscard]] bool waitIdle() override;
    [[nodiscard]] Format depthTargetFormat() const noexcept override;
    [[nodiscard]] GpuMemoryStatus memoryStatus() const override;

    /// GPU のメモリを確保できなかったことを数える（Texture・Buffer の作成から呼ぶ）
    void noteAllocationFailure() const noexcept { ++m_allocationFailures; }
    /// VK_EXT_memory_budget を有効にしたか
    [[nodiscard]] bool memoryBudgetEnabled() const noexcept { return m_memoryBudget; }

    // ハンドルが指す Vulkan のオブジェクト（CommandList が使う）。無い・古いハンドルなら nullptr

    [[nodiscard]] const Buffer* buffer(BufferHandle handle) const noexcept;
    [[nodiscard]] const Texture* texture(TextureHandle handle) const noexcept;
    [[nodiscard]] const GraphicsPipeline* pipeline(PipelineHandle handle) const noexcept;
    [[nodiscard]] const BindGroup* bindGroup(BindGroupHandle handle) const noexcept;
    [[nodiscard]] const Sampler* sampler(SamplerHandle handle) const noexcept;

private:
    /// 送るための Uploader（最初に送るときに作る）。作れなければ nullptr
    [[nodiscard]] Uploader* uploader();
    /// ハンドルで作ったリソースをすべて破棄する（使う側から順に）
    void destroyResources() noexcept;

    VkPhysicalDevice m_physicalDevice = VK_NULL_HANDLE;
    VkDevice m_device = VK_NULL_HANDLE;
    VkQueue m_queue = VK_NULL_HANDLE;
    VmaAllocator m_allocator = nullptr;
    std::uint32_t m_queueFamily = 0;
    VkFormat m_depthFormat = VK_FORMAT_UNDEFINED;
    GpuInfo m_gpu;
    bool m_debugUtils = false;
    bool m_frameTiming = false;
    float m_maxSamplerAnisotropy = 1.0F;
    bool m_memoryBudget = false;
    /// 確保できなかった回数（const の Device から作るリソースも数えるので mutable）
    mutable std::uint32_t m_allocationFailures = 0;
    /// memoryStatus を呼んだ回数（VMA のフレームの番号に使う）
    mutable std::uint32_t m_budgetQueries = 0;

    // ハンドルで作ったリソース（#36）。allocator・device より先に、destroyResources で破棄する
    rhi::ResourcePool<Buffer, rhi::BufferTag> m_buffers;
    rhi::ResourcePool<Texture, rhi::TextureTag> m_textures;
    rhi::ResourcePool<Sampler, rhi::SamplerTag> m_samplers;
    rhi::ResourcePool<ShaderModule, rhi::ShaderTag> m_shaders;
    rhi::ResourcePool<BindGroupLayout, rhi::BindGroupLayoutTag> m_bindGroupLayouts;
    rhi::ResourcePool<BindGroup, rhi::BindGroupTag> m_bindGroups;
    rhi::ResourcePool<GraphicsPipeline, rhi::PipelineTag> m_pipelines;
    rhi::ResourcePool<std::unique_ptr<TextureReadback>, rhi::ReadbackTag> m_readbacks;
    std::optional<Uploader> m_uploader;
};

/// 表示用の GPU の種類（"discrete" など。ログ用の英語）
[[nodiscard]] std::string_view gpuTypeName(VkPhysicalDeviceType type) noexcept;

} // namespace ppa3d::rhi::vk
