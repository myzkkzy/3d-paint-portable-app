#pragma once

// ペイントのテクスチャと表示用の合成（#81、ADR-039、ADR-043）
//   塗った画素は GPU のテクスチャだけにある（ADR-039）。ここでは次の 2 つを持つ。
//   - レイヤーのテクスチャ：レイヤーの ID とチャンネルで引く。チャンネルを確保したレイヤーにだけ作る
//   - 合成のテクスチャ：マテリアルごとに 1 枚（RGBA8 sRGB、ミップマップ付き）。メッシュはこれを読んで描く。
//     ドキュメントのテクスチャセットがあるマテリアルは、ベースの値から始めてレイヤーを下から重ねる。
//     無いマテリアル（塗れないモデル・三角形の無いマテリアル）は、1×1 をマテリアルの基本色で塗りつぶす
//   合成し直すのは、印を付けたもの（markDirty）だけ。フレームの描画の前（recordOffscreen）に行う。
//   MVP で合成するのはベースカラーだけ（ラフネスなどは #86 以降）

#include "core/Channel.h"
#include "core/Document.h"
#include "core/Mesh.h"
#include "rhi/Handle.h"
#include "rhi/Types.h"

#include <glm/vec4.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ppa3d::rhi {
class CommandList;
class Device;
} // namespace ppa3d::rhi

namespace ppa3d::render {

/// レイヤーのテクスチャ・合成のテクスチャを持ち、合成を記録する。Device より先に破棄すること
class PaintTextures
{
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// shader_dir の composite.vert.spv と composite.frag.spv を読み、サンプラーと pipeline を作る。
    /// シェーダーを読めなければ rhi::InitError（ShaderLoadFailed）、
    /// サンプラー・layout・pipeline を作れなければ rhi::InitError（ResourceCreateFailed）を投げる
    [[nodiscard]] static std::unique_ptr<PaintTextures> create(
        rhi::Device& device, const std::filesystem::path& shader_dir);

    PaintTextures(Key /*key*/, rhi::Device& device)
        : m_device(&device)
    {}
    ~PaintTextures();

    PaintTextures(const PaintTextures&) = delete;
    PaintTextures& operator=(const PaintTextures&) = delete;
    PaintTextures(PaintTextures&&) = delete;
    PaintTextures& operator=(PaintTextures&&) = delete;

    /// メッシュの pipeline の set 1 の layout（binding 0 に合成のテクスチャ）
    [[nodiscard]] rhi::BindGroupLayoutHandle materialLayout() const noexcept
    {
        return m_materialLayout;
    }

    /// materials（モデルのマテリアル）と document（無ければ nullptr）から、合成のテクスチャを作り直す。
    /// 前のテクスチャ（レイヤーのテクスチャも）は壊すので、GPU がそれを使い終わってから呼ぶこと。
    /// document は、次に rebuild するまで生きていること。すべて合成し直す印を付ける。
    /// 作れなければ false（理由はログに出す。そのマテリアルは描かない）
    [[nodiscard]] bool rebuild(std::span<const core::Material> materials,
                               const core::Document* document);

    /// material 番目のマテリアルの BindGroup（set 1）。無ければ無効なハンドル
    [[nodiscard]] rhi::BindGroupHandle materialGroup(std::uint32_t material) const noexcept;

    /// layer_id のレイヤーの channel のテクスチャ（ドキュメントの解像度。ミップマップなし）。
    /// 無ければ作る（作った直後は透明）。ドキュメントが無い・作れなければ無効なハンドル（理由はログに出す）
    [[nodiscard]] rhi::TextureHandle ensureLayerTexture(core::LayerId layer_id,
                                                        core::Channel channel);
    /// 作ってあれば、layer_id のレイヤーの channel のテクスチャ。無ければ無効なハンドル
    [[nodiscard]] rhi::TextureHandle layerTexture(core::LayerId layer_id,
                                                  core::Channel channel) const noexcept;

    /// document の texture_set 番目のテクスチャセットを、次のフレームの前に合成し直す
    /// （塗った・レイヤーの設定を変えたとき）
    void markDirty(std::size_t texture_set) noexcept;
    /// すべて合成し直す
    void markAllDirty() noexcept;

    /// 印を付けた合成のテクスチャを合成し直し、ミップマップを作り直す
    /// （FrameRecorder::recordOffscreen から呼ぶ）
    void recordComposite(rhi::CommandList& commands);

private:
    /// マテリアル 1 つ分の合成のテクスチャ
    struct Composite
    {
        rhi::TextureHandle texture;
        /// メッシュの set 1（texture と m_meshSampler）
        rhi::BindGroupHandle group;
        /// 合成の始めに塗りつぶす値（リニア）。テクスチャセットがあればそのベースの値、無ければマテリアルの基本色
        glm::vec4 baseColor{1.0F};
        /// document のテクスチャセットの番号（無ければ空）
        std::optional<std::size_t> textureSet;
        bool dirty = true;
    };

    /// レイヤーのチャンネルのテクスチャ
    struct LayerTexture
    {
        rhi::TextureHandle texture;
        /// 合成の pipeline の set 0（texture と m_layerSampler）
        rhi::BindGroupHandle group;
    };
    using LayerKey = std::pair<core::LayerId, core::Channel>;

    void createResources(const std::filesystem::path& shader_dir);
    [[nodiscard]] std::optional<Composite> createComposite(std::uint32_t material,
                                                           rhi::Extent2D size);
    void destroyComposite(const Composite& composite) noexcept;
    void destroyLayerTexture(const LayerTexture& layer) noexcept;
    void destroyTextures() noexcept;
    /// composite に、テクスチャセットの見えているレイヤーを下から重ねる（ベースカラーだけ）
    void drawLayers(rhi::CommandList& commands, const core::TextureSet& texture_set) const;

    rhi::Device* m_device;
    rhi::ShaderHandle m_vertexShader;
    rhi::ShaderHandle m_fragmentShader;
    /// メッシュが合成のテクスチャを読む（線形補間・繰り返し・ミップマップ）
    rhi::SamplerHandle m_meshSampler;
    /// 合成がレイヤーを読む（同じ大きさなので最も近い画素を読む）
    rhi::SamplerHandle m_layerSampler;
    rhi::BindGroupLayoutHandle m_materialLayout;
    rhi::BindGroupLayoutHandle m_layerLayout;
    rhi::PipelineHandle m_pipeline;

    const core::Document* m_document = nullptr;
    /// マテリアルの番号の順
    std::vector<Composite> m_composites;
    std::map<LayerKey, LayerTexture> m_layers;
};

} // namespace ppa3d::render
