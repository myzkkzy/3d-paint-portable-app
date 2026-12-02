#pragma once

// 色付きの立方体を、カメラと深度テストを使って描く（#31、ADR-025）
//   M2 の途中の仮の中身。glTF の読込（#32）でメッシュを、カメラ操作（#33）でカメラを差し替え、
//   render::Renderer（rhi の抽象の上で描く）ができたら置き換える（ADR-019）。
//   カメラの行列はフレームごとの UBO（set 0、binding 0）で頂点シェーダーに渡す。

#include "core/Camera.h"
#include "rhi/vulkan/Buffer.h"
#include "rhi/vulkan/FrameRecorder.h"
#include "rhi/vulkan/GraphicsPipeline.h"
#include "rhi/vulkan/ShaderModule.h"
#include "rhi/vulkan/Surface.h"

#include <glm/vec3.hpp>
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

/// 位置と色（sRGB）を持つ頂点。shaders/mesh.vert の入力と同じ並び
struct ColoredVertex
{
    glm::vec3 position{0.0F};
    glm::vec3 color{0.0F};
};

/// 頂点とインデックス（三角形のリスト。表は反時計回り）
struct ColoredMesh
{
    std::vector<ColoredVertex> vertices;
    std::vector<std::uint16_t> indices;
};

/// 原点を中心にした一辺 1 の立方体。面ごとに色が違う（+X 赤、−X 水色、+Y 緑、−Y 紫、+Z 青、−Z 黄）
[[nodiscard]] ColoredMesh coloredCube();

/// shaders/mesh.vert・mesh.frag で ColoredMesh を描く。
/// Device より先に破棄し、これを使う Surface より後に破棄すること
class MeshRenderer final : public FrameRecorder
{
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// shader_dir の mesh.vert.spv と mesh.frag.spv を読み、mesh を uploader で GPU に送る。
    /// シェーダーを読めなければ InitError（ShaderLoadFailed）、
    /// バッファや descriptor を作れなければ InitError（ResourceCreateFailed）を投げる。pipeline は prepare で作る
    [[nodiscard]] static std::unique_ptr<MeshRenderer> create(const Device& device,
                                                              Uploader& uploader,
                                                              const std::filesystem::path& shader_dir,
                                                              const ColoredMesh& mesh);

    explicit MeshRenderer(Key /*key*/) {}
    ~MeshRenderer() override;

    MeshRenderer(const MeshRenderer&) = delete;
    MeshRenderer& operator=(const MeshRenderer&) = delete;
    MeshRenderer(MeshRenderer&&) = delete;
    MeshRenderer& operator=(MeshRenderer&&) = delete;

    /// 形式が前回と同じなら何もしない。違えば GPU の処理の完了を待ってから pipeline を作り直す。
    /// 深度テストを使い、裏向きの面は描かない
    [[nodiscard]] bool prepare(const RenderTargetFormats& formats) override;
    /// カメラの行列を frame.frameIndex の UBO に書いてから描く
    void record(const FrameContext& frame) override;

    /// 次に記録するフレームから使う
    void setCamera(const core::Camera& camera) noexcept { m_camera = camera; }
    [[nodiscard]] const core::Camera& camera() const noexcept { return m_camera; }

private:
    void createDescriptors();

    const Device* m_device = nullptr;
    ShaderModule m_vertexShader;
    ShaderModule m_fragmentShader;
    std::optional<Buffer> m_vertexBuffer;
    std::optional<Buffer> m_indexBuffer;
    std::uint32_t m_indexCount = 0;
    /// フレームごとのカメラの UBO（CPU から書く。GPU が前のフレームで読んでいる間に書き換えないよう分ける）
    std::array<std::optional<Buffer>, kFramesInFlight> m_cameraBuffers{};
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_descriptorPool = VK_NULL_HANDLE;
    /// pool から確保する（pool と一緒に解放される）
    std::array<VkDescriptorSet, kFramesInFlight> m_descriptorSets{};
    core::Camera m_camera;
    // pipeline は set layout と shader module を使って作るので、デストラクタで先に破棄する
    std::optional<GraphicsPipeline> m_pipeline;
    RenderTargetFormats m_formats;
};

} // namespace ppa3d::rhi::vk
