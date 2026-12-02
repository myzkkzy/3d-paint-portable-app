#pragma once

// GPU の選択と VkDevice・queue（#21、ADR-005）
//   必須の機能（Vulkan 1.3、dynamic rendering、synchronization2、VK_KHR_swapchain、
//   描画と表示を同じ queue family でできること）を満たす GPU から 1 つ選び、device を作る。

#include "rhi/vulkan/InitError.h"
#include "rhi/vulkan/Vma.h"

#include <volk.h>

#include <cstdint>
#include <memory>
#include <optional>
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
};

struct DeviceDesc
{
    /// 使う GPU の番号（--gpu）。無い・範囲外・非対応なら自動で選ぶ
    std::optional<std::uint32_t> gpuIndex;
};

/// VkDevice と描画・表示用の queue、GPU メモリの allocator（VMA）を持つ（RAII）。
/// Instance より先に破棄すること。破棄時は GPU の処理の完了を待ってから allocator → device の順に破棄する
class Device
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
    ~Device();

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

    /// 深度バッファの形式（#30、ADR-024）。深度の描画先にでき、シェーダーから読める形式
    [[nodiscard]] VkFormat depthFormat() const noexcept { return m_depthFormat; }

    /// GPU メモリの allocator（VMA。#28）。確保したものは Device より先に解放すること
    [[nodiscard]] VmaAllocator allocator() const noexcept { return m_allocator; }

    /// Vulkan のオブジェクトに名前を付ける（RenderDoc や Validation のメッセージに出る）。
    /// debug utils が無効なときは何もしない
    void setObjectName(VkObjectType type, std::uint64_t handle, std::string_view name) const;

    template<class Handle>
    void setObjectName(VkObjectType type, Handle handle, std::string_view name) const
    {
        // Vulkan のハンドルは 64bit 環境ではすべてポインタ型。debug utils には整数で渡す
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        setObjectName(type, reinterpret_cast<std::uint64_t>(handle), name);
    }

private:
    VkPhysicalDevice m_physicalDevice = VK_NULL_HANDLE;
    VkDevice m_device = VK_NULL_HANDLE;
    VkQueue m_queue = VK_NULL_HANDLE;
    VmaAllocator m_allocator = nullptr;
    std::uint32_t m_queueFamily = 0;
    VkFormat m_depthFormat = VK_FORMAT_UNDEFINED;
    GpuInfo m_gpu;
    bool m_debugUtils = false;
};

/// 表示用の GPU の種類（"discrete" など。ログ用の英語）
[[nodiscard]] std::string_view gpuTypeName(VkPhysicalDeviceType type) noexcept;

} // namespace ppa3d::rhi::vk
