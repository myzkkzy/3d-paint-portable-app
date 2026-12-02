#pragma once

// SPIR-V のシェーダー（#27）。glslc でビルドした .spv（実行ファイルの隣の shaders/）を読む

#include <volk.h>

#include <filesystem>

namespace ppa3d::rhi::vk {

class Device;

/// VkShaderModule（RAII。ムーブだけできる）。Device より先に破棄すること
class ShaderModule
{
public:
    /// .spv を読んで VkShaderModule を作る。
    /// ファイルが無い・SPIR-V でない・作れないときは InitError（ShaderLoadFailed）を投げる
    [[nodiscard]] static ShaderModule load(const Device& device, const std::filesystem::path& path);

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
