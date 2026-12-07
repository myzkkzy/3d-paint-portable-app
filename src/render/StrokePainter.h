#pragma once

// 深度パスと投影スタンプ（#82、ADR-009、ADR-044）
//   ストロークを始めるときに、カメラから見た深度をテクスチャに描く（ストロークの間は視点が変わらないので 1 回だけ）。
//   スタンプを数十個ずつまとめ（#189、ADR-050）、塗るテクスチャセットのマテリアルの区分を UV 空間に広げて描き、画面上のブラシの円に入っていて、
//   カメラの側を向いていて、手前の面に隠れていない所に、ストロークのマスクの濃さを書く（shaders/paint.frag）

#include "core/Brush.h"
#include "core/Camera.h"
#include "render/GpuMesh.h"
#include "render/PaintTextures.h"
#include "rhi/Handle.h"
#include "rhi/Types.h"

#include <glm/vec4.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>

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

    /// stamps を targets のマスクに書く（recordDepth の後で呼ぶ。同じ view を渡す）。
    /// frame_index（FrameContext::frameIndex）のバッファを書き換えるので、1 フレームに 1 回だけ呼ぶ
    void recordStamps(rhi::CommandList& commands,
                      std::uint32_t frame_index,
                      const StrokeView& view,
                      const GpuMesh& mesh,
                      std::span<const core::BrushStamp> stamps,
                      float hardness,
                      std::span<const StrokeTarget> targets);

private:
    /// スタンプを入れるバッファ 1 つと、その BindGroup
    struct StampPage
    {
        rhi::BufferHandle buffer;
        rhi::BindGroupHandle group;
    };
    /// まとめて 1 回で描くスタンプ
    struct StampBatch
    {
        std::size_t page = 0;
        std::uint32_t first = 0;
        std::uint32_t count = 0;
        /// 囲む四角（NDC。左上と右下）
        glm::vec4 bounds{0.0F};
    };

    void createResources(const std::filesystem::path& shader_dir);
    /// extent の深度のテクスチャと BindGroup を用意する。作れなければ false
    [[nodiscard]] bool ensureDepthTexture(rhi::Extent2D extent);
    void destroyDepthTexture() noexcept;
    /// pages にバッファを 1 つ足す。作れなければ false（理由はログに出す）
    [[nodiscard]] bool addStampPage(std::vector<StampPage>& pages);
    /// stamps をバッファに書き、まとめ方を決める（画面に掛からないものは除く）
    [[nodiscard]] std::vector<StampBatch> prepareBatches(std::vector<StampPage>& pages,
                                                         std::span<const core::BrushStamp> stamps,
                                                         rhi::Extent2D extent);

    rhi::Device* m_device;
    rhi::ShaderHandle m_depthVertexShader;
    rhi::ShaderHandle m_depthFragmentShader;
    rhi::ShaderHandle m_paintVertexShader;
    rhi::ShaderHandle m_paintFragmentShader;
    /// 深度を最も近い画素で読む
    rhi::SamplerHandle m_depthSampler;
    rhi::BindGroupLayoutHandle m_depthLayout;
    rhi::BindGroupLayoutHandle m_stampLayout;
    rhi::PipelineHandle m_depthPipeline;
    rhi::PipelineHandle m_paintPipeline;
    /// カメラから見た深度（ストロークを始めたフレームの描画先と同じ大きさ）
    rhi::TextureHandle m_depthTexture;
    rhi::BindGroupHandle m_depthGroup;
    rhi::Extent2D m_depthExtent;
    /// フレームごとのスタンプのバッファ。足りなければ足し、減らさない
    std::array<std::vector<StampPage>, rhi::kFramesInFlight> m_stampPages;
};

} // namespace ppa3d::render
