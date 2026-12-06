#pragma once

// 描画パイプライン（#27）
//   dynamic rendering 用（VkPipelineRenderingCreateInfo で描画先の形式を渡す。RenderPass は使わない）。
//   viewport と scissor は動的に設定する（描画先の大きさが変わっても作り直さない）。

#include "rhi/Types.h"

#include <volk.h>

#include <optional>
#include <span>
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
    /// 頂点バッファの並び（空なら頂点バッファを使わない。頂点はシェーダーが gl_VertexIndex から決める）
    std::span<const VkVertexInputBindingDescription> vertexBindings;
    std::span<const VkVertexInputAttributeDescription> vertexAttributes;
    /// descriptor set layout（set 0 から順に。空なら descriptor を使わない）
    std::span<const VkDescriptorSetLayout> setLayouts;
    /// push constant の範囲（空なら使わない）
    std::span<const VkPushConstantRange> pushConstantRanges;
    /// 隠す面（VK_CULL_MODE_BACK_BIT で裏向きの面を描かない）。表は反時計回り（glTF と同じ。ADR-025）
    VkCullModeFlags cullMode = VK_CULL_MODE_NONE;
    /// 色の混ぜ方（None なら上書き）
    BlendState blend = BlendState::None;
    /// デバッグ用の名前（debug utils）
    std::string_view name;
};

/// VkPipeline と VkPipelineLayout（RAII。ムーブだけできる）。Device より先に破棄すること。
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
