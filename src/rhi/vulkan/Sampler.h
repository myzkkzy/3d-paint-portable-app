#pragma once

// テクスチャの読み方（VkSampler。#81、ADR-043）

#include "rhi/Types.h"

#include <volk.h>

#include <optional>

namespace ppa3d::rhi::vk {

class Device;

/// VkSampler（RAII。ムーブだけできる）。Device より先に破棄すること
class Sampler
{
public:
    /// 作れなければ std::nullopt（理由はログに出す）
    [[nodiscard]] static std::optional<Sampler> create(const Device& device,
                                                       const SamplerDesc& desc);

    ~Sampler();

    Sampler(const Sampler&) = delete;
    Sampler& operator=(const Sampler&) = delete;
    Sampler(Sampler&& other) noexcept;
    Sampler& operator=(Sampler&& other) noexcept;

    [[nodiscard]] VkSampler handle() const noexcept { return m_sampler; }

private:
    Sampler() = default;
    void reset() noexcept;

    VkDevice m_device = VK_NULL_HANDLE;
    VkSampler m_sampler = VK_NULL_HANDLE;
};

} // namespace ppa3d::rhi::vk
