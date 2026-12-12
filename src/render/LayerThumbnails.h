#pragma once

// レイヤーのサムネイル（#91、ADR-055）
//   レイヤーのテクスチャ（最大 4K）を、GPU で kThumbnailSize 四方に縮めて描き（thumbnail.frag）、
//   それを非同期に CPU へ読み戻す。CPU は GPU を待たない（ADR-005）。
//   描き直すのは印を付けたレイヤーだけ（塗った・取り消した・やり直したとき）。
//   描くのはフレームの記録の中（record）、読み戻しを始めるのはそのフレームを GPU に送った後（poll）。
//   MVP で描くのはベースカラーだけ

#include "core/Document.h"
#include "core/Image.h"
#include "rhi/Handle.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace ppa3d::rhi {
class CommandList;
class Device;
} // namespace ppa3d::rhi

namespace ppa3d::render {

/// サムネイルの 1 辺の画素の数
inline constexpr std::uint32_t kThumbnailSize = 64;

/// 読み終わったサムネイル 1 枚
struct LayerThumbnail
{
    core::LayerId layer{};
    /// kThumbnailSize 四方の RGBA8（RGB は sRGB）。透明な所は A が 0
    core::ImageRgba8 image;
};

/// poll の結果
struct ThumbnailPoll
{
    /// 読み終わったもの（古い順）
    std::vector<LayerThumbnail> ready;
    /// まだ描いていない・読んでいるものがあるか（あれば、また poll する）
    bool pending = false;
};

/// レイヤーのベースカラーのテクスチャを引く（無ければ無効なハンドル）
using ThumbnailSource = std::function<rhi::TextureHandle(core::LayerId)>;

/// レイヤーのサムネイルを描いて読み戻す。Device より先に破棄すること
class LayerThumbnails
{
public:
    /// shader_dir の composite.vert.spv と thumbnail.frag.spv を読み、pipeline を作る。
    /// 作れなければ rhi::InitError を投げる
    [[nodiscard]] static std::unique_ptr<LayerThumbnails> create(
        rhi::Device& device, const std::filesystem::path& shader_dir);

    explicit LayerThumbnails(rhi::Device& device)
        : m_device(&device)
    {}
    ~LayerThumbnails();

    LayerThumbnails(const LayerThumbnails&) = delete;
    LayerThumbnails& operator=(const LayerThumbnails&) = delete;
    LayerThumbnails(LayerThumbnails&&) = delete;
    LayerThumbnails& operator=(LayerThumbnails&&) = delete;

    /// layer のサムネイルを次のフレームで描き直す
    void markDirty(core::LayerId layer);
    /// 印を付けたレイヤーを縮めて描く（フレームの記録の中で、レイヤーへの書き込みの後に呼ぶ）。
    /// texture_size はレイヤーのテクスチャの 1 辺。読んでいる途中のものは、読み終わるまで描かない
    void record(rhi::CommandList& commands,
                const ThumbnailSource& source,
                std::uint32_t texture_size);
    /// 描いたものの読み戻しを始め、読み終わったものを返す（フレームを GPU に送った後に呼ぶ。待たない）
    [[nodiscard]] ThumbnailPoll poll();

    /// layer のサムネイルを捨てる（レイヤーのテクスチャを壊すとき。読んでいれば GPU の完了を待つ）
    void forget(core::LayerId layer);
    /// すべて捨てる（ドキュメントを替えたとき）
    void clear();

private:
    struct Entry
    {
        /// 描き直す印
        bool dirty = true;
        /// 描いたが、まだ読み戻しを始めていない
        bool drawn = false;
        rhi::TextureHandle target;
        rhi::BindGroupHandle group;
        /// group が指しているレイヤーのテクスチャ（変わったら作り直す）
        rhi::TextureHandle source;
        rhi::ReadbackHandle readback;
    };

    void createResources(const std::filesystem::path& shader_dir);
    /// entry の描く先と BindGroup を、source に合わせて用意する。できなければ false
    [[nodiscard]] bool prepare(core::LayerId layer, Entry& entry, rhi::TextureHandle source);
    void destroyEntry(Entry& entry) noexcept;

    rhi::Device* m_device;
    rhi::ShaderHandle m_vertexShader;
    rhi::ShaderHandle m_fragmentShader;
    rhi::SamplerHandle m_sampler;
    rhi::BindGroupLayoutHandle m_layout;
    rhi::PipelineHandle m_pipeline;
    std::map<core::LayerId, Entry> m_entries;
};

} // namespace ppa3d::render
