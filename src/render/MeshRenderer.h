#pragma once

// モデル（core::Model）を、カメラ・深度テスト・簡単なライティングで描く（#31、#34、ADR-025、ADR-028）
//   rhi の抽象（rhi::Device・rhi::CommandList）だけで描く（#36、ADR-030）。
//   カメラの行列とライティングはフレームごとの UBO（set 0、binding 0）で渡し、
//   マテリアルの基本色は区分（Submesh）ごとに push constant で渡す。

#include "core/Mesh.h"
#include "rhi/FrameRecorder.h"
#include "rhi/Handle.h"
#include "rhi/Types.h"

#include <glm/vec4.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace ppa3d::rhi {
class Device;
} // namespace ppa3d::rhi

namespace ppa3d::render {

/// shaders/mesh.vert・mesh.frag で core::Model を描く。
/// Device より先に破棄し、これを使う Surface より後に破棄すること
class MeshRenderer final : public rhi::FrameRecorder
{
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// shader_dir の mesh.vert.spv と mesh.frag.spv を読み、model の位置・法線・インデックスを
    /// GPU に送る（UV はまだ使わない）。
    /// シェーダーを読めなければ rhi::InitError（ShaderLoadFailed）、model が空か壊れている（core::isValid）・
    /// バッファや BindGroup を作れなければ rhi::InitError（ResourceCreateFailed）を投げる。pipeline は prepare で作る
    [[nodiscard]] static std::unique_ptr<MeshRenderer> create(
        rhi::Device& device, const std::filesystem::path& shader_dir, const core::Model& model);

    MeshRenderer(Key /*key*/, rhi::Device& device)
        : m_device(&device)
    {}
    ~MeshRenderer() override;

    MeshRenderer(const MeshRenderer&) = delete;
    MeshRenderer& operator=(const MeshRenderer&) = delete;
    MeshRenderer(MeshRenderer&&) = delete;
    MeshRenderer& operator=(MeshRenderer&&) = delete;

    /// 形式が前回と同じなら何もしない。違えば GPU の処理の完了を待ってから pipeline を作り直す。
    /// 深度テストを使い、裏向きの面は描かない
    [[nodiscard]] bool prepare(const rhi::RenderTargetFormats& formats) override;
    /// frame.camera の行列とライティングを frame.frameIndex の UBO に書いてから、区分ごとに描く
    void record(rhi::CommandList& commands, const rhi::FrameContext& frame) override;

    /// 描くモデルを替える（「ファイル > 開く」。#35）。新しいモデルを GPU に送ってから、
    /// GPU の処理の完了を待って古いものと入れ替える。記録の外（フレームの間）で呼ぶこと。
    /// model が空か壊れている・GPU に送れなければ false を返し、前のモデルを描き続ける（理由はログに出す）
    [[nodiscard]] bool setModel(const core::Model& model);

private:
    /// 1 回の描画（Submesh 1 つ）
    struct DrawRange
    {
        std::uint32_t firstIndex = 0;
        std::uint32_t indexCount = 0;
        /// マテリアルの基本色（リニア）
        glm::vec4 baseColor{1.0F};
    };

    /// GPU に送ったモデル
    struct GpuModel
    {
        rhi::BufferHandle positions;
        rhi::BufferHandle normals;
        rhi::BufferHandle indices;
        std::vector<DrawRange> draws;
    };

    /// model を GPU に送る。送れなければ std::nullopt（作りかけのバッファは壊す。理由はログに出す）
    [[nodiscard]] std::optional<GpuModel> uploadModel(const core::Model& model);
    void destroyModel(const GpuModel& model) noexcept;
    void createFrameResources();

    rhi::Device* m_device;
    rhi::ShaderHandle m_vertexShader;
    rhi::ShaderHandle m_fragmentShader;
    GpuModel m_model;
    /// フレームごとの UBO（カメラとライティング。CPU から書く。
    /// GPU が前のフレームで読んでいる間に書き換えないよう分ける）と、それを指す BindGroup
    std::array<rhi::BufferHandle, rhi::kFramesInFlight> m_frameBuffers{};
    rhi::BindGroupLayoutHandle m_frameLayout;
    std::array<rhi::BindGroupHandle, rhi::kFramesInFlight> m_frameGroups{};
    rhi::PipelineHandle m_pipeline;
    rhi::RenderTargetFormats m_formats;
};

} // namespace ppa3d::render
