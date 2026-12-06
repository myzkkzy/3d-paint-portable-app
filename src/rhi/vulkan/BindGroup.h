#pragma once

// rhi の BindGroupLayout・BindGroup の Vulkan 実装（#36、ADR-030）
//   BindGroupLayout は VkDescriptorSetLayout。BindGroup は VkDescriptorSet を 1 つと、
//   （UBO とテクスチャ。テクスチャは #81）
//   それを確保する小さな VkDescriptorPool を持つ（作る・壊すのは読み込み時だけで、数も少ないため）。

#include "rhi/Types.h"

#include <volk.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace ppa3d::rhi::vk {

class Buffer;
class Device;
class Sampler;
class Texture;

/// VkDescriptorSetLayout（RAII。ムーブだけできる）。Device より先に破棄すること
class BindGroupLayout
{
public:
    /// 作れなければ std::nullopt（理由はログに出す）
    [[nodiscard]] static std::optional<BindGroupLayout> create(
        const Device& device, std::span<const BindGroupLayoutEntry> entries, std::string_view name);

    ~BindGroupLayout();

    BindGroupLayout(const BindGroupLayout&) = delete;
    BindGroupLayout& operator=(const BindGroupLayout&) = delete;
    BindGroupLayout(BindGroupLayout&& other) noexcept;
    BindGroupLayout& operator=(BindGroupLayout&& other) noexcept;

    [[nodiscard]] VkDescriptorSetLayout handle() const noexcept { return m_layout; }
    [[nodiscard]] const std::vector<BindGroupLayoutEntry>& entries() const noexcept
    {
        return m_entries;
    }

private:
    BindGroupLayout() = default;
    void reset() noexcept;

    VkDevice m_device = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_layout = VK_NULL_HANDLE;
    std::vector<BindGroupLayoutEntry> m_entries;
};

/// BindGroup に結び付けるもの 1 つ（Device がハンドルから引いて渡す）。
/// UBO なら buffer、テクスチャなら texture と sampler を指す
struct BoundResource
{
    std::uint32_t binding = 0;
    const Buffer* buffer = nullptr;
    std::uint64_t offset = 0;
    /// 0 ならバッファの最後まで
    std::uint64_t size = 0;
    const Texture* texture = nullptr;
    const Sampler* sampler = nullptr;
};

/// VkDescriptorPool と、そこから確保した VkDescriptorSet 1 つ（RAII。ムーブだけできる）。
/// Device より先に破棄すること。GPU が使っている間に破棄しないこと
class BindGroup
{
public:
    /// layout の並びで作り、resources を書き込む。作れない・並びと種類が合わなければ std::nullopt（理由はログに出す）
    [[nodiscard]] static std::optional<BindGroup> create(const Device& device,
                                                         const BindGroupLayout& layout,
                                                         std::span<const BoundResource> resources,
                                                         std::string_view name);

    ~BindGroup();

    BindGroup(const BindGroup&) = delete;
    BindGroup& operator=(const BindGroup&) = delete;
    BindGroup(BindGroup&& other) noexcept;
    BindGroup& operator=(BindGroup&& other) noexcept;

    [[nodiscard]] VkDescriptorSet handle() const noexcept { return m_set; }

private:
    BindGroup() = default;
    void reset() noexcept;

    VkDevice m_device = VK_NULL_HANDLE;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    /// m_pool から確保する（pool を破棄すれば一緒に解放される）
    VkDescriptorSet m_set = VK_NULL_HANDLE;
};

} // namespace ppa3d::rhi::vk
