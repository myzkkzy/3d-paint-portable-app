#pragma once

// モデル（core::Model）を、カメラ・深度テスト・簡単なライティングで描く（#31、#34、ADR-025、ADR-028）
//   M2 の途中の仮の中身。render::Renderer（rhi の抽象の上で描く）ができたら置き換える（ADR-019）。
//   カメラの行列とライティングはフレームごとの UBO（set 0、binding 0）で渡し、
//   マテリアルの基本色は区分（Submesh）ごとに push constant で渡す。

#include "core/Mesh.h"
#include "rhi/vulkan/Buffer.h"
#include "rhi/vulkan/FrameRecorder.h"
#include "rhi/vulkan/GraphicsPipeline.h"
#include "rhi/vulkan/ShaderModule.h"
#include "rhi/vulkan/Surface.h"

#include <glm/vec4.hpp>
#include <volk.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace ppa3d::rhi::vk {

class Device;
class Uploader;

/// shaders/mesh.vert・mesh.frag で core::Model を描く。
/// Device より先に破棄し、これを使う Surface より後に破棄すること
class MeshRenderer final : public FrameRecorder
{
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// shader_dir の mesh.vert.spv と mesh.frag.spv を読み、model の位置・法線・インデックスを
    /// uploader で GPU に送る（UV はまだ使わない）。
    /// シェーダーを読めなければ InitError（ShaderLoadFailed）、model が空か壊れている（core::isValid）・
    /// バッファや descriptor を作れなければ InitError（ResourceCreateFailed）を投げる。pipeline は prepare で作る
    [[nodiscard]] static std::unique_ptr<MeshRenderer> create(const Device& device,
                                                              Uploader& uploader,
                                                              const std::filesystem::path& shader_dir,
                                                              const core::Model& model);

    explicit MeshRenderer(Key /*key*/) {}
    ~MeshRenderer() override;

    MeshRenderer(const MeshRenderer&) = delete;
    MeshRenderer& operator=(const MeshRenderer&) = delete;
    MeshRenderer(MeshRenderer&&) = delete;
    MeshRenderer& operator=(MeshRenderer&&) = delete;

    /// 形式が前回と同じなら何もしない。違えば GPU の処理の完了を待ってから pipeline を作り直す。
    /// 深度テストを使い、裏向きの面は描かない
    [[nodiscard]] bool prepare(const RenderTargetFormats& formats) override;
    /// frame.camera の行列とライティングを frame.frameIndex の UBO に書いてから、区分ごとに描く
    void record(const FrameContext& frame) override;

    /// 描くモデルを替える（「ファイル > 開く」。#35）。新しいモデルを GPU に送ってから、
    /// GPU の処理の完了を待って古いものと入れ替える。記録の外（フレームの間）で呼ぶこと。
    /// model が空か壊れている・GPU に送れなければ false を返し、前のモデルを描き続ける（理由はログに出す）
    [[nodiscard]] bool setModel(Uploader& uploader, const core::Model& model);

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
        std::optional<Buffer> positions;
        std::optional<Buffer> normals;
        std::optional<Buffer> indices;
        std::vector<DrawRange> draws;
    };

    /// model を GPU に送る。送れなければ std::nullopt（理由はログに出す）
    [[nodiscard]] std::optional<GpuModel> uploadModel(Uploader& uploader,
                                                      const core::Model& model) const;
    void createDescriptors();

    const Device* m_device = nullptr;
    ShaderModule m_vertexShader;
    ShaderModule m_fragmentShader;
    GpuModel m_model;
    /// フレームごとの UBO（カメラとライティング。CPU から書く。
    /// GPU が前のフレームで読んでいる間に書き換えないよう分ける）
    std::array<std::optional<Buffer>, kFramesInFlight> m_frameBuffers{};
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_descriptorPool = VK_NULL_HANDLE;
    /// pool から確保する（pool と一緒に解放される）
    std::array<VkDescriptorSet, kFramesInFlight> m_descriptorSets{};
    // pipeline は set layout と shader module を使って作るので、デストラクタで先に破棄する
    std::optional<GraphicsPipeline> m_pipeline;
    RenderTargetFormats m_formats;
};

} // namespace ppa3d::rhi::vk
