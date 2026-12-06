#pragma once

// モデル（core::Model）を、カメラ・深度テスト・簡単なライティングで描く（#31、#34、ADR-025、ADR-028）
//   rhi の抽象（rhi::Device・rhi::CommandList）だけで描く（#36、ADR-030）。
//   カメラの行列とライティングはフレームごとの UBO（set 0、binding 0）で渡す。
//   色は、マテリアルごとの合成のテクスチャ（set 1、binding 0。PaintTextures。#81、ADR-043）を UV で読む。

#include "core/Mesh.h"
#include "render/PaintTextures.h"
#include "rhi/FrameRecorder.h"
#include "rhi/Handle.h"
#include "rhi/Types.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace ppa3d::core {
class Document;
} // namespace ppa3d::core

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
    /// shader_dir の mesh.vert.spv・mesh.frag.spv・合成のシェーダーを読み、model の位置・法線・UV・
    /// インデックスを GPU に送る。合成のテクスチャは、ドキュメントが無いとき（マテリアルの基本色の 1×1）で作る。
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
    /// 合成し直す印の付いたマテリアルの合成のテクスチャを作り直す
    void recordOffscreen(rhi::CommandList& commands, const rhi::FrameContext& frame) override;
    /// frame.camera の行列とライティングを frame.frameIndex の UBO に書いてから、区分ごとに描く
    void record(rhi::CommandList& commands, const rhi::FrameContext& frame) override;

    /// 描くモデルを替える（「ファイル > 開く」。#35）。新しいモデルを GPU に送ってから、
    /// GPU の処理の完了を待って古いものと入れ替える。記録の外（フレームの間）で呼ぶこと。
    /// model が空か壊れている・GPU に送れなければ false を返し、前のモデルを描き続ける（理由はログに出す）。
    /// 替えたら、ドキュメントは外れる（setDocument(nullptr) と同じ。新しいモデルのドキュメントを後で渡す）
    [[nodiscard]] bool setModel(const core::Model& model);

    /// 表示するドキュメント（#81）。今のモデルのマテリアルとドキュメントのテクスチャセットで、合成のテクスチャを
    /// 作り直す（レイヤーのテクスチャも作り直すので、塗った中身は消える）。GPU の処理の完了を待ってから行う。
    /// document は、次に setDocument・setModel を呼ぶまで生きていること。nullptr なら基本色だけで描く。
    /// 記録の外で呼ぶこと。作れなければ false（理由はログに出す）
    [[nodiscard]] bool setDocument(const core::Document* document);

    /// ペイントのテクスチャ（塗る処理・テストが、レイヤーのテクスチャを引くのに使う）
    [[nodiscard]] PaintTextures& paintTextures() noexcept { return *m_paint; }

private:
    /// 1 回の描画（Submesh 1 つ）
    struct DrawRange
    {
        std::uint32_t firstIndex = 0;
        std::uint32_t indexCount = 0;
        /// Model::materials の番号
        std::uint32_t materialIndex = 0;
    };

    /// GPU に送ったモデル
    struct GpuModel
    {
        rhi::BufferHandle positions;
        rhi::BufferHandle normals;
        /// UV（モデルに無ければ 0 で埋める）
        rhi::BufferHandle uvs;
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
    /// 今のモデルのマテリアル（ドキュメントを替えたときに合成のテクスチャを作り直すため）
    std::vector<core::Material> m_materials;
    std::unique_ptr<PaintTextures> m_paint;
    /// フレームごとの UBO（カメラとライティング。CPU から書く。
    /// GPU が前のフレームで読んでいる間に書き換えないよう分ける）と、それを指す BindGroup
    std::array<rhi::BufferHandle, rhi::kFramesInFlight> m_frameBuffers{};
    rhi::BindGroupLayoutHandle m_frameLayout;
    std::array<rhi::BindGroupHandle, rhi::kFramesInFlight> m_frameGroups{};
    rhi::PipelineHandle m_pipeline;
    rhi::RenderTargetFormats m_formats;
};

} // namespace ppa3d::render
