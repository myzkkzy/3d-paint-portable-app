#pragma once

// 描画パイプライン（#27）
//   dynamic rendering 用（VkPipelineRenderingCreateInfo で描画先の形式を渡す。RenderPass は使わない）。
//   viewport と scissor は動的に設定する（描画先の大きさが変わっても作り直さない）。

#include <volk.h>

#include <optional>
#include <string_view>

namespace ppa3d::rhi::vk {

class Device;

struct GraphicsPipelineDesc
{
    VkShaderModule vertexShader = VK_NULL_HANDLE;
    VkShaderModule fragmentShader = VK_NULL_HANDLE;
    /// 色の描画先の形式（1 枚）
    VkFormat colorFormat = VK_FORMAT_UNDEFINED;
    /// 深度の描画先の形式。描画先に深度バッファがあれば、深度テストを使わなくても同じ形式を渡す
    /// （dynamic rendering では pipeline と描画先の形式が一致している必要がある）
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    /// 深度テストと深度の書き込みをするか（reverse-Z：手前ほど大きい値で、GREATER で比べる。ADR-024）
    bool depthTest = false;
    /// デバッグ用の名前（debug utils）
    std::string_view name;
};

/// VkPipeline と VkPipelineLayout（RAII。ムーブだけできる）。Device より先に破棄すること。
/// 今は頂点入力・descriptor を使わない（M2 で足す）
class GraphicsPipeline
{
public:
    /// 作れなければ std::nullopt（理由はログに出す。フレーム中に作り直すことがあるので例外にしない）
    [[nodiscard]] static std::optional<GraphicsPipeline> create(const Device& device,
                                                                const GraphicsPipelineDesc& desc);

    ~GraphicsPipeline();

    GraphicsPipeline(const GraphicsPipeline&) = delete;
    GraphicsPipeline& operator=(const GraphicsPipeline&) = delete;
    GraphicsPipeline(GraphicsPipeline&& other) noexcept;
    GraphicsPipeline& operator=(GraphicsPipeline&& other) noexcept;

    [[nodiscard]] VkPipeline handle() const noexcept { return m_pipeline; }
    [[nodiscard]] VkPipelineLayout layout() const noexcept { return m_layout; }

private:
    GraphicsPipeline() = default;
    void reset() noexcept;

    VkDevice m_device = VK_NULL_HANDLE;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
};

} // namespace ppa3d::rhi::vk
