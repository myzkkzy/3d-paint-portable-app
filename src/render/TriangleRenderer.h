#pragma once

// 三角形を描く（#27。M1 の描画の確認用）
//   rhi の抽象（rhi::Device・rhi::CommandList）だけで描く（#36、ADR-030）。

#include "rhi/FrameRecorder.h"
#include "rhi/Handle.h"
#include "rhi/Types.h"

#include <filesystem>
#include <memory>

namespace ppa3d::rhi {
class Device;
} // namespace ppa3d::rhi

namespace ppa3d::render {

/// shaders/triangle.vert・triangle.frag で、頂点バッファなしに三角形を 1 つ描く。
/// Device より先に破棄し、これを使う Surface より後に破棄すること
class TriangleRenderer final : public rhi::FrameRecorder
{
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// shader_dir の triangle.vert.spv と triangle.frag.spv を読む。
    /// 失敗したら rhi::InitError（ShaderLoadFailed）を投げる。pipeline は prepare で作る
    [[nodiscard]] static std::unique_ptr<TriangleRenderer> create(
        rhi::Device& device, const std::filesystem::path& shader_dir);

    TriangleRenderer(Key /*key*/, rhi::Device& device)
        : m_device(&device)
    {}
    ~TriangleRenderer() override;

    TriangleRenderer(const TriangleRenderer&) = delete;
    TriangleRenderer& operator=(const TriangleRenderer&) = delete;
    TriangleRenderer(TriangleRenderer&&) = delete;
    TriangleRenderer& operator=(TriangleRenderer&&) = delete;

    /// 形式が前回と同じなら何もしない。違えば GPU の処理の完了を待ってから pipeline を作り直す。
    /// 深度テストは使わない（深度バッファがあれば形式だけ合わせる）
    [[nodiscard]] bool prepare(const rhi::RenderTargetFormats& formats) override;
    void record(rhi::CommandList& commands, const rhi::FrameContext& frame) override;

    /// pipeline を作った形式（まだ作っていなければどちらも Format::Undefined）
    [[nodiscard]] const rhi::RenderTargetFormats& formats() const noexcept { return m_formats; }

private:
    rhi::Device* m_device;
    rhi::ShaderHandle m_vertexShader;
    rhi::ShaderHandle m_fragmentShader;
    rhi::PipelineHandle m_pipeline;
    rhi::RenderTargetFormats m_formats;
};

} // namespace ppa3d::render
