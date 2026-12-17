#pragma once

// モデル（core::Model）を、カメラ・深度テスト・PBR のライティングで描く（#31、#34、ADR-025、ADR-072、ADR-073）
//   rhi の抽象（rhi::Device・rhi::CommandList）だけで描く（#36、ADR-030）。
//   カメラの行列と環境光の回転・露出はフレームごとの UBO（set 0、binding 0）で渡す。
//   色は、マテリアルごとの合成のテクスチャ（set 1、binding 0〜4 にチャンネルごと。PaintTextures。#81、ADR-043）を
//   UV で読む。光は HDRI の環境光だけ（set 2。EnvironmentLighting。#107）。
//   1 チャンネルだけの表示（#105、ADR-071）では、陰を付けずにそのチャンネルの値を出す。

#include "core/Brush.h"
#include "core/Lighting.h"
#include "core/Mesh.h"
#include "core/StrokeTiles.h"
#include "render/EnvironmentLighting.h"
#include "render/GpuMesh.h"
#include "render/PaintTextures.h"
#include "render/StrokePainter.h"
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
    /// shader_dir の mesh.vert.spv・mesh.frag.spv・合成と環境光のシェーダーを読み、model の位置・法線・UV・
    /// インデックスを GPU に送る。合成のテクスチャは、ドキュメントが無いとき（マテリアルの基本色の 1×1）で作る。
    /// environment は環境光の HDRI（#107）。nullptr・使えない画像なら一様な環境で照らす。前計算は最初の recordOffscreen で行う。
    /// シェーダーを読めなければ rhi::InitError（ShaderLoadFailed）、model が空か壊れている（core::isValid）・
    /// バッファや BindGroup を作れなければ rhi::InitError（ResourceCreateFailed）を投げる。pipeline は prepare で作る
    [[nodiscard]] static std::unique_ptr<MeshRenderer> create(
        rhi::Device& device,
        const std::filesystem::path& shader_dir,
        const core::Model& model,
        const core::EnvironmentImage* environment = nullptr);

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
    /// 最初のフレームなら、環境光の前計算をする（#107）。
    /// frame.stroke があれば、ストロークを塗る（始めなら深度とマスクの用意、スタンプ、終わりならレイヤーへの書き込み）。
    /// それから、合成し直す印の付いたマテリアルの合成のテクスチャを作り直す
    void recordOffscreen(rhi::CommandList& commands, const rhi::FrameContext& frame) override;
    /// frame.camera の行列と環境光の回転を frame.frameIndex の UBO に書いてから、区分ごとに描く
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
    /// 環境光（テストが前計算の結果を確かめるのに使う）
    [[nodiscard]] const EnvironmentLighting& environmentLighting() const noexcept
    {
        return *m_environment;
    }

private:
    /// model を GPU に送る。送れなければ std::nullopt（作りかけのバッファは壊す。理由はログに出す）
    [[nodiscard]] std::optional<GpuMesh> uploadModel(const core::Model& model);
    void destroyModel(const GpuMesh& model) noexcept;
    void createFrameResources();
    /// ストローク 1 フレーム分を記録する（recordOffscreen から呼ぶ。ADR-044）
    void recordStroke(rhi::CommandList& commands,
                      const rhi::FrameContext& frame,
                      const core::StrokeFrame& stroke);
    /// 変わりうるタイルを求め、ストロークをレイヤーに書き込む（ADR-053）
    void commitStroke(rhi::CommandList& commands);

    rhi::Device* m_device;
    rhi::ShaderHandle m_vertexShader;
    rhi::ShaderHandle m_fragmentShader;
    GpuMesh m_model;
    /// 今のモデルのマテリアル（ドキュメントを替えたときに合成のテクスチャを作り直すため）
    std::vector<core::Material> m_materials;
    /// 今のモデルの位置・UV・インデックス・区分の CPU 側の写し（Undo のタイルを求める。ADR-053）
    core::Mesh m_cpuMesh;
    /// 塗っているストロークの視点と、スタンプが掛かった画面の範囲（塗っていなければ空）
    std::optional<StrokeView> m_strokeView;
    core::ScreenCoverage m_strokeCoverage;
    std::unique_ptr<PaintTextures> m_paint;
    /// 深度パスと投影スタンプ（m_paint より先に壊す）
    std::unique_ptr<StrokePainter> m_stroke;
    /// 環境光の HDRI と前計算の結果（#107）
    std::unique_ptr<EnvironmentLighting> m_environment;
    /// フレームごとの UBO（カメラとライティング。CPU から書く。
    /// GPU が前のフレームで読んでいる間に書き換えないよう分ける）と、それを指す BindGroup
    std::array<rhi::BufferHandle, rhi::kFramesInFlight> m_frameBuffers{};
    rhi::BindGroupLayoutHandle m_frameLayout;
    std::array<rhi::BindGroupHandle, rhi::kFramesInFlight> m_frameGroups{};
    rhi::PipelineHandle m_pipeline;
    rhi::RenderTargetFormats m_formats;
};

} // namespace ppa3d::render
