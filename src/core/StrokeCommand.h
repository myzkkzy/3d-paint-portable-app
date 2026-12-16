#pragma once

// ストロークのコマンド（#78、#89、ADR-010、ADR-040、ADR-053）
//   ストロークは、ドラッグの間に GPU のテクスチャへ直接塗り（ADR-009）、塗り終わってから
//   CommandHistory::push で履歴に入れる（実行し直さない）。
//   画素の変化（タイルの差分。ADR-010）の取り消し・やり直しは PixelChange に任せる。中身は render が作る（ADR-053）。
//   ブラシの入力は持たない（入力から描き直す方式は ADR-010 で採用しなかった）

#include "core/Channel.h"
#include "core/Command.h"
#include "core/Document.h"

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace ppa3d::core {

/// テクスチャの画素の変化 1 回分（変わったタイルの前後の内容など）。render が実装する（ADR-053）
class PixelChange
{
public:
    PixelChange() = default;
    virtual ~PixelChange() = default;

    PixelChange(const PixelChange&) = delete;
    PixelChange& operator=(const PixelChange&) = delete;
    PixelChange(PixelChange&&) = delete;
    PixelChange& operator=(PixelChange&&) = delete;

    /// 変化の前の画素に戻す
    virtual void undo() = 0;
    /// 変化の後の画素にする
    virtual void redo() = 0;
    /// 持っているデータの大きさ（バイト）
    [[nodiscard]] virtual std::size_t memoryBytes() const noexcept = 0;
};

/// ストロークで塗ったレイヤー 1 枚分
struct StrokeLayer
{
    LayerId layer;
    /// このストロークで初めて確保したチャンネル（取り消したら手放す）
    std::vector<Channel> allocatedChannels;
};

/// ストロークを始める前に、塗るレイヤーの channels（塗るチャンネル。#104、ADR-070）を確保する（F-17）。
/// 塗るのは、塗る対象のテクスチャセット（ADR-065）の、ロックしていない塗る対象のレイヤーだけ。
/// render（PaintTextures::beginStroke）と同じ条件で選ぶ（ADR-044）。塗るレイヤー・チャンネルが無ければ空
[[nodiscard]] std::vector<StrokeLayer> prepareStrokeLayers(Document& document,
                                                           std::span<const Channel> channels);

/// ブラシのストローク 1 回分。1 回のストロークは、テクスチャセットごとの塗る対象のレイヤーを
/// まとめて塗る（ADR-044）ので、それらをまとめて 1 回で取り消す（ADR-053）
class StrokeCommand final : public Command
{
public:
    /// layers：塗ったレイヤー。pixels：画素の変化（無ければ空でよい）
    StrokeCommand(std::vector<StrokeLayer> layers, std::unique_ptr<PixelChange> pixels);

    [[nodiscard]] CommandType type() const noexcept override { return CommandType::Stroke; }

    /// 画素を戻し、このストロークで確保したチャンネルを手放す
    void undo(Document& document) override;
    /// このストロークで確保したチャンネルを確保し直し、画素を塗った後に戻す
    void redo(Document& document) override;

    [[nodiscard]] std::size_t memoryBytes() const noexcept override;

    [[nodiscard]] const std::vector<StrokeLayer>& layers() const noexcept { return m_layers; }

private:
    std::vector<StrokeLayer> m_layers;
    std::unique_ptr<PixelChange> m_pixels;
};

} // namespace ppa3d::core
