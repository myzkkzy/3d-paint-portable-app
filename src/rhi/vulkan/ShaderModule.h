#pragma once

// SPIR-V のシェーダー（#27）。glslc でビルドした .spv（実行ファイルの隣の shaders/）を読む

#include <volk.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>

namespace ppa3d::rhi::vk {

class Device;

/// VkShaderModule（RAII。ムーブだけできる）。Device より先に破棄すること
class ShaderModule
{
public:
    /// .spv を読んで VkShaderModule を作る。
    /// ファイルが無い・SPIR-V でない・作れないときは InitError（ShaderLoadFailed）を投げる
    [[nodiscard]] static ShaderModule load(const Device& device, const std::filesystem::path& path);

    /// SPIR-V の語の並びから作る。SPIR-V でない・作れないときは std::nullopt（理由はログに出す。#36）
    [[nodiscard]] static std::optional<ShaderModule> create(const Device& device,
                                                            std::span<const std::uint32_t> code,
                                                            std::string_view name);

    ShaderModule() = default;
    ~ShaderModule();

    ShaderModule(const ShaderModule&) = delete;
    ShaderModule& operator=(const ShaderModule&) = delete;
    ShaderModule(ShaderModule&& other) noexcept;
    ShaderModule& operator=(ShaderModule&& other) noexcept;

    [[nodiscard]] VkShaderModule handle() const noexcept { return m_module; }

private:
    void reset() noexcept;

    VkDevice m_device = VK_NULL_HANDLE;
    VkShaderModule m_module = VK_NULL_HANDLE;
};

} // namespace ppa3d::rhi::vk
