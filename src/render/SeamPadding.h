#pragma once

// UV の継ぎ目対策（dilation。#85、F-06、ADR-047）
//   テクスチャセットごとに、UV アイランドの外側の各テクセルから一番近いアイランドのテクセルへの相対位置の表を持つ。
//   合成（shaders/composite.frag）はこの表を見て、外側のテクセルを一番近い内側の色で埋める。
//   表は UV だけで決まるので、ドキュメントを作ったときに 1 回だけ描く。塗るたびの描画は増えない

#include "render/GpuMesh.h"
#include "rhi/Handle.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace ppa3d::rhi {
class CommandList;
class Device;
} // namespace ppa3d::rhi

namespace ppa3d::render {

/// 表を持ち、描く。Device より先に破棄すること
class SeamPadding
{
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// shader_dir のシェーダーを読み、サンプラー・layout・pipeline を作る。
    /// シェーダーを読めなければ rhi::InitError（ShaderLoadFailed）、
    /// 作れなければ rhi::InitError（ResourceCreateFailed）を投げる
    [[nodiscard]] static std::unique_ptr<SeamPadding> create(
        rhi::Device& device, const std::filesystem::path& shader_dir);

    SeamPadding(Key /*key*/, rhi::Device& device)
        : m_device(&device)
    {}
    ~SeamPadding();

    SeamPadding(const SeamPadding&) = delete;
    SeamPadding& operator=(const SeamPadding&) = delete;
    SeamPadding(SeamPadding&&) = delete;
    SeamPadding& operator=(SeamPadding&&) = delete;

    /// 表をすべて壊す（GPU が使い終わってから呼ぶこと）
    void clear() noexcept;
    /// 前の表を壊し、materials（テクスチャセットごとのマテリアルの番号）の順に size 四方の表を作る。
    /// 中身は次の record で描く。作れなければ false（理由はログに出す。継ぎ目対策なしで描ける）
    [[nodiscard]] bool rebuild(std::span<const std::uint32_t> materials, std::uint32_t size);

    /// texture_set 番目の表。無ければ無効なハンドル
    [[nodiscard]] rhi::TextureHandle offsets(std::size_t texture_set) const noexcept;

    /// まだ描いていない表を描く（合成の前に記録する）。mesh は、表を作ったときのモデル
    void record(rhi::CommandList& commands, const GpuMesh& mesh);

private:
    /// 表のテクスチャと、それを次の回で読む BindGroup
    struct OffsetTexture
    {
        rhi::TextureHandle texture;
        rhi::BindGroupHandle group;
    };
    struct Map
    {
        OffsetTexture offsets;
        std::uint32_t materialIndex = 0;
    };

    void createResources(const std::filesystem::path& shader_dir);
    [[nodiscard]] OffsetTexture createOffsetTexture(std::uint32_t size, std::string_view name);
    void destroyOffsetTexture(const OffsetTexture& texture) noexcept;
    void recordMap(rhi::CommandList& commands, const GpuMesh& mesh, const Map& map);

    rhi::Device* m_device;
    rhi::ShaderHandle m_islandVertexShader;
    rhi::ShaderHandle m_islandFragmentShader;
    rhi::ShaderHandle m_stepVertexShader;
    rhi::ShaderHandle m_stepFragmentShader;
    rhi::SamplerHandle m_sampler;
    rhi::BindGroupLayoutHandle m_layout;
    rhi::PipelineHandle m_islandPipeline;
    rhi::PipelineHandle m_stepPipeline;

    /// テクスチャセットの番号の順
    std::vector<Map> m_maps;
    /// 表と交互に描く作業用のテクスチャ（すべての表で使い回す）
    OffsetTexture m_work;
    bool m_pending = false;
};

} // namespace ppa3d::render
