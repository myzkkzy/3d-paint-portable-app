#pragma once

// 三角形を描く（#27。M1 の描画の確認用）
//   M2 で render::Renderer（rhi の抽象の上で描く）に置き換えるまでの仮の中身（ADR-019）。

#include "rhi/vulkan/FrameRecorder.h"
#include "rhi/vulkan/GraphicsPipeline.h"
#include "rhi/vulkan/ShaderModule.h"

#include <volk.h>

#include <filesystem>
#include <memory>
#include <optional>

namespace ppa3d::rhi::vk {

class Device;

/// shaders/triangle.vert・triangle.frag で、頂点バッファなしに三角形を 1 つ描く。
/// Device より先に破棄し、これを使う Surface より後に破棄すること
class TriangleRenderer final : public FrameRecorder
{
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// shader_dir の triangle.vert.spv と triangle.frag.spv を読む。
    /// 失敗したら InitError（ShaderLoadFailed）を投げる。pipeline は prepare で作る
    [[nodiscard]] static std::unique_ptr<TriangleRenderer> create(
        const Device& device, const std::filesystem::path& shader_dir);

    explicit TriangleRenderer(Key /*key*/) {}
    ~TriangleRenderer() override = default;

    TriangleRenderer(const TriangleRenderer&) = delete;
    TriangleRenderer& operator=(const TriangleRenderer&) = delete;
    TriangleRenderer(TriangleRenderer&&) = delete;
    TriangleRenderer& operator=(TriangleRenderer&&) = delete;

    /// 形式が前回と同じなら何もしない。違えば GPU の処理の完了を待ってから pipeline を作り直す。
    /// 深度テストは使わない（深度バッファがあれば形式だけ合わせる）
    [[nodiscard]] bool prepare(const RenderTargetFormats& formats) override;
    void record(VkCommandBuffer command_buffer, VkExtent2D extent) const override;

    /// pipeline を作った形式（まだ作っていなければどちらも VK_FORMAT_UNDEFINED）
    [[nodiscard]] const RenderTargetFormats& formats() const noexcept { return m_formats; }

private:
    const Device* m_device = nullptr;
    ShaderModule m_vertexShader;
    ShaderModule m_fragmentShader;
    // shader module より後に宣言し、先に破棄する
    std::optional<GraphicsPipeline> m_pipeline;
    RenderTargetFormats m_formats;
};

} // namespace ppa3d::rhi::vk
