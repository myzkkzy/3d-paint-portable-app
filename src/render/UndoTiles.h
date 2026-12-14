#pragma once

// Undo のタイルの前後の中身（#89、ADR-010、ADR-053）
//   ストロークをレイヤーに書き込むフレームで、変わりうるタイル（core::strokeTiles）の書き込む前と後の中身を、
//   CPU 側のメモリのバッファ（rhi::MemoryUsage::HostStorage）に GPU で写しておく。
//   取り消し・やり直しは、そのバッファからレイヤーのテクスチャへ写す命令を次のフレームで記録する。
//   CPU は GPU の完了を待たず、読み戻しもしない（ADR-005）。命令は記録した順に GPU が行うので、
//   書き込みの前に取り消しても、取り消しを続けても、順序は崩れない。
//   ストローク 1 回分（Entry）を core::PixelChange（TilePixelChange）として app の履歴に渡す。
//   履歴から捨てられたら、GPU が使い終わるのを待ってから（フレームを数えて）バッファを壊す。

#include "core/Channel.h"
#include "core/Document.h"
#include "core/StrokeCommand.h"
#include "core/StrokeTiles.h"
#include "rhi/Handle.h"
#include "rhi/Types.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace ppa3d::rhi {
class CommandList;
class Device;
} // namespace ppa3d::rhi

namespace ppa3d::render {

/// レイヤーのチャンネルのテクスチャを引く（無ければ無効なハンドル）
using LayerTextureLookup = std::function<rhi::TextureHandle(core::LayerId, core::Channel)>;
/// レイヤー（とそのテクスチャセット）の画素が変わったので、合成とサムネイルを描き直す印を付ける
using MarkDirty = std::function<void(std::size_t, core::LayerId)>;

/// Undo のタイルを持ち、写す命令を記録する。std::shared_ptr で持つ（TilePixelChange は weak_ptr で指す）。
/// Device より先に破棄すること。破棄・clear の前に、GPU がバッファを使い終わっていること
class UndoTiles
{
public:
    explicit UndoTiles(rhi::Device& device)
        : m_device(&device)
    {}
    ~UndoTiles();

    UndoTiles(const UndoTiles&) = delete;
    UndoTiles& operator=(const UndoTiles&) = delete;
    UndoTiles(UndoTiles&&) = delete;
    UndoTiles& operator=(UndoTiles&&) = delete;

    /// フレームの記録を始める（使い終わったバッファを壊す）。recordOffscreen の始めに 1 回呼ぶ
    void beginFrame();

    // ストロークの書き込み（PaintTextures::recordCommitStroke から）

    /// 1 つのテクスチャセットの書き込みの前に呼ぶ。tiles（core::tileRect の番号）の今の中身を
    /// バッファに写す命令を記録する。layer_texture は 1 辺 texture_size。
    /// 写せたら、後で recordAfter に渡す番号。tiles が空・バッファを作れなければ空（理由はログに出す）
    [[nodiscard]] std::optional<std::size_t> recordBefore(rhi::CommandList& commands,
                                                          std::size_t texture_set,
                                                          core::LayerId layer,
                                                          core::Channel channel,
                                                          rhi::TextureHandle layer_texture,
                                                          std::uint32_t texture_size,
                                                          std::span<const std::uint32_t> tiles);
    /// recordBefore で写したタイルの、書き込んだ後の中身を source（同じ大きさ）から写す命令を記録する
    void recordAfter(rhi::CommandList& commands, std::size_t slot, rhi::TextureHandle source);

    /// ストローク 1 回分の書き込みを終える。写したものがあれば、takeChanges で渡す
    void finishStroke();

    /// 書き込みを終えたストロークの画素の変化（古い順）。取り出したものは返さない
    [[nodiscard]] std::vector<std::unique_ptr<core::PixelChange>> takeChanges();

    // 取り消し・やり直し（TilePixelChange から）

    /// stroke のストロークの前（after が false）か後（true）の中身を、次のフレームで写すよう頼む
    void requestApply(std::uint64_t stroke, bool after);
    /// 頼まれた順に、写す命令を記録する（フレームの記録の中で、ストロークの書き込みの後に呼ぶ）。
    /// max_count があれば、古いものからその数だけ記録し、残りは次に呼ぶまで残す
    /// （レイヤーの複製・結合と、頼まれた順に記録するため。#210、ADR-064）
    void recordRequests(rhi::CommandList& commands,
                        const LayerTextureLookup& layer_texture,
                        const MarkDirty& mark_dirty,
                        std::optional<std::size_t> max_count = std::nullopt);
    /// 頼まれたものが残っているか
    [[nodiscard]] bool hasRequests() const noexcept { return !m_requests.empty(); }
    /// まだ記録していない頼みの数
    [[nodiscard]] std::size_t requestCount() const noexcept { return m_requests.size(); }
    /// stroke のストロークのバッファを、GPU が使い終わってから壊す
    void release(std::uint64_t stroke) noexcept;

    /// すべて壊す（モデル・ドキュメントを替えたとき。GPU の処理の完了を待ってから呼ぶ）。
    /// 前のストロークを指す TilePixelChange は、何もしなくなる
    void clear() noexcept;

    /// 持っているストロークの数（壊すのを待っているものも含む。テスト用）
    [[nodiscard]] std::size_t entryCount() const noexcept { return m_entries.size(); }

    /// weak_ptr を渡すために、自分を指す shared_ptr を覚えておく（PaintTextures が作った直後に呼ぶ）
    void setSelf(const std::shared_ptr<UndoTiles>& self) { m_self = self; }

private:
    /// 1 つのテクスチャセットのレイヤーのタイル
    struct TileSet
    {
        std::size_t textureSet = 0;
        core::LayerId layer{};
        core::Channel channel = core::Channel::BaseColor;
        std::vector<rhi::BufferTextureRegion> regions;
        rhi::BufferHandle before;
        rhi::BufferHandle after;
    };
    /// ストローク 1 回分
    struct Entry
    {
        std::vector<TileSet> sets;
        /// 最後にバッファを使う命令を記録したフレーム
        std::uint64_t lastUse = 0;
        /// 履歴から捨てられた（GPU が使い終わったら壊す）
        bool released = false;
    };
    struct Request
    {
        std::uint64_t id = 0;
        bool after = false;
    };

    void destroyEntry(const Entry& entry) noexcept;
    /// 今のフレームの記録で、entry のバッファを使う
    void touch(Entry& entry) const noexcept { entry.lastUse = m_frame; }

    rhi::Device* m_device;
    std::weak_ptr<UndoTiles> m_self;
    std::uint64_t m_frame = 0;
    std::uint64_t m_nextId = 1;
    std::map<std::uint64_t, Entry> m_entries;
    /// 書き込み中のストローク
    std::vector<TileSet> m_open;
    /// 書き込みを終え、まだ履歴に渡していないストロークの番号
    std::vector<std::uint64_t> m_finished;
    std::vector<Request> m_requests;
};

/// ストローク 1 回分の画素の変化（UndoTiles のバッファを指す）。UndoTiles が先に無くなっても安全
class TilePixelChange final : public core::PixelChange
{
public:
    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): 番号とバイト数は UndoTiles だけが渡す
    TilePixelChange(std::weak_ptr<UndoTiles> tiles, std::uint64_t stroke, std::size_t bytes)
        : m_tiles(std::move(tiles))
        , m_id(stroke)
        , m_bytes(bytes)
    {}
    ~TilePixelChange() override;

    TilePixelChange(const TilePixelChange&) = delete;
    TilePixelChange& operator=(const TilePixelChange&) = delete;
    TilePixelChange(TilePixelChange&&) = delete;
    TilePixelChange& operator=(TilePixelChange&&) = delete;

    void undo() override;
    void redo() override;
    [[nodiscard]] std::size_t memoryBytes() const noexcept override { return m_bytes; }
    [[nodiscard]] std::uint64_t strokeId() const noexcept { return m_id; }

private:
    std::weak_ptr<UndoTiles> m_tiles;
    std::uint64_t m_id;
    std::size_t m_bytes;
};

} // namespace ppa3d::render
