#pragma once

// 深度パスと投影スタンプ（#82、ADR-009、ADR-044）
//   ストロークを始めるときに、カメラから見た深度をテクスチャに描く（ストロークの間は視点が変わらないので 1 回だけ）。
//   スタンプごとに、塗るテクスチャセットのマテリアルの区分を UV 空間に広げて描き、画面上のブラシの円に入っていて、
//   カメラの側を向いていて、手前の面に隠れていない所に、ストロークのマスクの濃さを書く（shaders/paint.frag）

#include "core/Brush.h"
#include "core/Camera.h"
#include "render/GpuMesh.h"
#include "render/PaintTextures.h"
#include "rhi/Handle.h"
#include "rhi/Types.h"

#include <filesystem>
#include <memory>
#include <span>

namespace ppa3d::rhi {
class CommandList;
class Device;
} // namespace ppa3d::rhi

namespace ppa3d::render {

/// カメラと描画先の大きさ（物理ピクセル）。画面に描くときと同じ値を渡す
struct StrokeView
{
    core::Camera camera;
    rhi::Extent2D extent;
};

/// 深度と投影スタンプを記録する。Device より先に破棄すること
class StrokePainter
{
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// shader_dir の depth・paint のシェーダーを読み、サンプラー・layout・pipeline を作る。
    /// シェーダーを読めなければ rhi::InitError（ShaderLoadFailed）、
    /// 作れなければ rhi::InitError（ResourceCreateFailed）を投げる
    [[nodiscard]] static std::unique_ptr<StrokePainter> create(
        rhi::Device& device, const std::filesystem::path& shader_dir);

    StrokePainter(Key /*key*/, rhi::Device& device)
        : m_device(&device)
    {}
    ~StrokePainter();

    StrokePainter(const StrokePainter&) = delete;
    StrokePainter& operator=(const StrokePainter&) = delete;
    StrokePainter(StrokePainter&&) = delete;
    StrokePainter& operator=(StrokePainter&&) = delete;

    /// view のカメラから見た mesh の深度を描く（ストロークを始めるフレームで呼ぶ）。
    /// 大きさが前と違えば、GPU の処理の完了を待ってから深度のテクスチャを作り直す。描けなければ false
    [[nodiscard]] bool recordDepth(rhi::CommandList& commands,
                                   const StrokeView& view,
                                   const GpuMesh& mesh);

    /// stamps を targets のマスクに書く（recordDepth の後で呼ぶ。同じ view を渡す）
    void recordStamps(rhi::CommandList& commands,
                      const StrokeView& view,
                      const GpuMesh& mesh,
                      std::span<const core::BrushStamp> stamps,
                      float hardness,
                      std::span<const StrokeTarget> targets);

private:
    void createResources(const std::filesystem::path& shader_dir);
    /// extent の深度のテクスチャと BindGroup を用意する。作れなければ false
    [[nodiscard]] bool ensureDepthTexture(rhi::Extent2D extent);
    void destroyDepthTexture() noexcept;

    rhi::Device* m_device;
    rhi::ShaderHandle m_depthVertexShader;
    rhi::ShaderHandle m_depthFragmentShader;
    rhi::ShaderHandle m_paintVertexShader;
    rhi::ShaderHandle m_paintFragmentShader;
    /// 深度を最も近い画素で読む
    rhi::SamplerHandle m_depthSampler;
    rhi::BindGroupLayoutHandle m_depthLayout;
    rhi::PipelineHandle m_depthPipeline;
    rhi::PipelineHandle m_paintPipeline;
    /// カメラから見た深度（ストロークを始めたフレームの描画先と同じ大きさ）
    rhi::TextureHandle m_depthTexture;
    rhi::BindGroupHandle m_depthGroup;
    rhi::Extent2D m_depthExtent;
};

} // namespace ppa3d::render
