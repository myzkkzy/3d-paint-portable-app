#pragma once

// ストロークのコマンド（#78、ADR-010、ADR-040）
//   ストロークは、ドラッグの間に GPU のテクスチャへ直接塗り（ADR-009）、塗り終わってから
//   CommandHistory::push で履歴に入れる（実行し直さない）。
//   画素の変化（タイルの差分。ADR-010）の取り消し・やり直しは PixelChange に任せる。中身は render が作る（#89）。
//   ブラシの入力は持たない（入力から描き直す方式は ADR-010 で採用しなかった）

#include "core/Channel.h"
#include "core/Command.h"
#include "core/Document.h"

#include <cstddef>
#include <memory>
#include <vector>

namespace ppa3d::core {

/// テクスチャの画素の変化 1 回分（変わったタイルの前後の内容など）。render が実装する（#89）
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

/// ブラシのストローク 1 回分
class StrokeCommand final : public Command
{
public:
    /// layer：塗ったレイヤー。
    /// allocated_channels：このストロークで初めて確保したチャンネル（取り消したら手放す）。
    /// pixels：画素の変化（無ければ空でよい）
    StrokeCommand(LayerId layer,
                  std::vector<Channel> allocated_channels,
                  std::unique_ptr<PixelChange> pixels);

    [[nodiscard]] CommandType type() const noexcept override { return CommandType::Stroke; }

    /// 画素を戻し、このストロークで確保したチャンネルを手放す
    void undo(Document& document) override;
    /// このストロークで確保したチャンネルを確保し直し、画素を塗った後に戻す
    void redo(Document& document) override;

    [[nodiscard]] std::size_t memoryBytes() const noexcept override;

    [[nodiscard]] LayerId layer() const noexcept { return m_layer; }
    [[nodiscard]] const std::vector<Channel>& allocatedChannels() const noexcept
    {
        return m_allocatedChannels;
    }

private:
    LayerId m_layer;
    std::vector<Channel> m_allocatedChannels;
    std::unique_ptr<PixelChange> m_pixels;
};

} // namespace ppa3d::core
