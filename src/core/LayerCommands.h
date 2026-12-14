#pragma once

// レイヤーの操作のコマンド（#90、F-11、ADR-040、ADR-054）
//   レイヤーの追加・削除・不透明度・表示切替・ブレンドモード（#92）・名前・ロック・並べ替え（#93、F-40、ADR-063）・
//   複製と下との結合（#210、ADR-064）を、Undo の履歴に入れる操作にする。
//   コマンドはレイヤーを ID で指す。外したレイヤーは、設定ごとコマンドが持ち、Undo で同じ ID のまま戻す。
//   塗った画素（GPU のテクスチャ）は、外している間も render が持っておく（ADR-054）。
//   外したまま履歴から捨てられたら、LayerReleaser で render にテクスチャを手放すよう頼む

#include "core/Command.h"
#include "core/Document.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>

namespace ppa3d::core {

/// ドキュメントから外したまま履歴から捨てたレイヤーの、GPU のテクスチャを手放す（render が作る。ADR-054）。
/// 空でもよい（何もしない）
using LayerReleaser = std::function<void(LayerId)>;

/// 下との結合で、新しいレイヤーに書く画素（#210、ADR-064）
struct LayerMerge
{
    /// レイヤーがあるテクスチャセットの番号
    std::size_t textureSet = 0;
    /// 下のレイヤー（ベースカラーが無ければ透明として扱う）
    LayerId lower{};
    /// 上のレイヤー（ベースカラーが無ければ透明として扱う）
    LayerId upper{};
    /// 結果を書く新しいレイヤー
    LayerId target{};
    /// 上のレイヤーの不透明度とブレンドモード（重ねるときに使う）
    float upperOpacity = 1.0F;
    BlendMode upperBlendMode = BlendMode::Normal;
};

/// 新しいレイヤーの画素を GPU で作る（render が作る。#210、ADR-064）。
/// どちらも、次のフレームで（取り消しのタイルの写しと頼んだ順に）行う。空の関数は何もしない
struct LayerPixelWriter
{
    /// source の確保済みのチャンネルのテクスチャを、target（texture_set の新しいレイヤー）に写す
    std::function<void(std::size_t texture_set, LayerId source, LayerId target)> copy;
    /// 下のレイヤーに上のレイヤーを重ねた結果のベースカラーを、新しいレイヤーに書く
    std::function<void(const LayerMerge& merge)> merge;
};

/// layer を下のレイヤーと結合できるか（#210、ADR-064）。一番下でなく、どちらも見えていて、ロックしていないこと
[[nodiscard]] bool canMergeDown(const Document& document, LayerId layer);

/// レイヤーを足す。足す位置は塗る対象のレイヤーのすぐ上（無ければ一番上）で、足したレイヤーを塗る対象にする
class AddLayerCommand final : public Command
{
public:
    AddLayerCommand(std::size_t texture_set, std::string name, LayerReleaser releaser);
    /// 取り消したまま捨てられたら、足したレイヤーのテクスチャを手放すよう頼む
    ~AddLayerCommand() override;

    AddLayerCommand(const AddLayerCommand&) = delete;
    AddLayerCommand& operator=(const AddLayerCommand&) = delete;
    AddLayerCommand(AddLayerCommand&&) = delete;
    AddLayerCommand& operator=(AddLayerCommand&&) = delete;

    [[nodiscard]] CommandType type() const noexcept override { return CommandType::AddLayer; }

    /// テクスチャセットが無ければ false
    [[nodiscard]] bool execute(Document& document) override;
    void undo(Document& document) override;
    void redo(Document& document) override;

    /// 足したレイヤーの ID（実行する前は 0）
    [[nodiscard]] LayerId layer() const noexcept { return m_layer; }

private:
    std::size_t m_textureSet;
    std::string m_name;
    LayerReleaser m_releaser;
    LayerId m_layer{};
    /// 足す前の塗る対象
    LayerId m_previousActive{};
    /// 取り消している間、外したレイヤーを持つ
    std::optional<RemovedLayer> m_removed;
};

/// レイヤーを消す。テクスチャセットの最後の 1 枚は消さない（塗る対象が無くなるため）
class DeleteLayerCommand final : public Command
{
public:
    DeleteLayerCommand(LayerId layer, LayerReleaser releaser);
    /// 消したまま捨てられたら、レイヤーのテクスチャを手放すよう頼む
    ~DeleteLayerCommand() override;

    DeleteLayerCommand(const DeleteLayerCommand&) = delete;
    DeleteLayerCommand& operator=(const DeleteLayerCommand&) = delete;
    DeleteLayerCommand(DeleteLayerCommand&&) = delete;
    DeleteLayerCommand& operator=(DeleteLayerCommand&&) = delete;

    [[nodiscard]] CommandType type() const noexcept override { return CommandType::DeleteLayer; }

    /// レイヤーが無い・テクスチャセットの最後の 1 枚なら false
    [[nodiscard]] bool execute(Document& document) override;
    void undo(Document& document) override;
    void redo(Document& document) override;

    /// 消したレイヤーの確保済みのチャンネルのテクスチャの大きさ（render が持っておく GPU のメモリ）。
    /// 取り消している間はレイヤーが戻っていて何も持たないので 0（#102、ADR-066）
    [[nodiscard]] std::size_t memoryBytes() const noexcept override
    {
        return m_removed ? m_textureBytes : 0;
    }

private:
    LayerId m_layer;
    LayerReleaser m_releaser;
    /// 消す前の塗る対象
    LayerId m_previousActive{};
    /// 消している間、外したレイヤーを持つ
    std::optional<RemovedLayer> m_removed;
    std::size_t m_textureBytes = 0;
};

/// レイヤーの不透明度を変える
class SetLayerOpacityCommand final : public Command
{
public:
    SetLayerOpacityCommand(LayerId layer, float opacity);

    [[nodiscard]] CommandType type() const noexcept override { return CommandType::LayerOpacity; }

    /// レイヤーが無い・値が変わらなければ false
    [[nodiscard]] bool execute(Document& document) override;
    void undo(Document& document) override;
    void redo(Document& document) override;

private:
    LayerId m_layer;
    float m_opacity;
    float m_previous = 1.0F;
};

/// レイヤーを表示する・隠す
class SetLayerVisibleCommand final : public Command
{
public:
    SetLayerVisibleCommand(LayerId layer, bool visible);

    [[nodiscard]] CommandType type() const noexcept override
    {
        return CommandType::LayerVisibility;
    }

    /// レイヤーが無い・値が変わらなければ false
    [[nodiscard]] bool execute(Document& document) override;
    void undo(Document& document) override;
    void redo(Document& document) override;

private:
    LayerId m_layer;
    bool m_visible;
};

/// レイヤーのブレンドモードを変える（#92、ADR-056）
class SetLayerBlendModeCommand final : public Command
{
public:
    SetLayerBlendModeCommand(LayerId layer, BlendMode mode);

    [[nodiscard]] CommandType type() const noexcept override { return CommandType::LayerBlendMode; }

    /// レイヤーが無い・値が変わらなければ false
    [[nodiscard]] bool execute(Document& document) override;
    void undo(Document& document) override;
    void redo(Document& document) override;

private:
    LayerId m_layer;
    BlendMode m_mode;
    BlendMode m_previous = BlendMode::Normal;
};

/// レイヤーの名前を変える（#93、ADR-063）
class RenameLayerCommand final : public Command
{
public:
    RenameLayerCommand(LayerId layer, std::string name);

    [[nodiscard]] CommandType type() const noexcept override { return CommandType::RenameLayer; }

    /// レイヤーが無い・名前が空・変わらなければ false
    [[nodiscard]] bool execute(Document& document) override;
    void undo(Document& document) override;
    void redo(Document& document) override;

private:
    LayerId m_layer;
    std::string m_name;
    std::string m_previous;
};

/// レイヤーをロックする・外す（#93、ADR-063）。ロックしたレイヤーの画素は変えない（塗れない）
class SetLayerLockedCommand final : public Command
{
public:
    SetLayerLockedCommand(LayerId layer, bool locked);

    [[nodiscard]] CommandType type() const noexcept override { return CommandType::LayerLock; }

    /// レイヤーが無い・値が変わらなければ false
    [[nodiscard]] bool execute(Document& document) override;
    void undo(Document& document) override;
    void redo(Document& document) override;

private:
    LayerId m_layer;
    bool m_locked;
};

/// レイヤーを同じテクスチャセットの中で動かす（#93、ADR-063）
class MoveLayerCommand final : public Command
{
public:
    /// position は動かした後の位置（先頭が一番下）。大きすぎれば一番上
    MoveLayerCommand(LayerId layer, std::size_t position);

    [[nodiscard]] CommandType type() const noexcept override { return CommandType::MoveLayer; }

    /// レイヤーが無い・位置が変わらなければ false
    [[nodiscard]] bool execute(Document& document) override;
    void undo(Document& document) override;
    void redo(Document& document) override;

private:
    LayerId m_layer;
    std::size_t m_position;
    std::size_t m_previous = 0;
};

/// レイヤーを複製する（#210、ADR-064）。すぐ上に、設定と画素を写した新しいレイヤーを作り、塗る対象にする
class DuplicateLayerCommand final : public Command
{
public:
    /// name は新しいレイヤーの名前（app が「〜 Copy」のように作る）
    DuplicateLayerCommand(LayerId source,
                          std::string name,
                          LayerReleaser releaser,
                          LayerPixelWriter writer);
    /// 取り消したまま捨てられたら、新しいレイヤーのテクスチャを手放すよう頼む
    ~DuplicateLayerCommand() override;

    DuplicateLayerCommand(const DuplicateLayerCommand&) = delete;
    DuplicateLayerCommand& operator=(const DuplicateLayerCommand&) = delete;
    DuplicateLayerCommand(DuplicateLayerCommand&&) = delete;
    DuplicateLayerCommand& operator=(DuplicateLayerCommand&&) = delete;

    [[nodiscard]] CommandType type() const noexcept override { return CommandType::DuplicateLayer; }

    /// レイヤーが無ければ false。確保済みのチャンネルがあれば、writer.copy で画素を写すよう頼む
    [[nodiscard]] bool execute(Document& document) override;
    void undo(Document& document) override;
    void redo(Document& document) override;

    /// 取り消している間、render が持っておく新しいレイヤーのテクスチャの大きさ。
    /// 複製している間はレイヤーがドキュメントにあり、履歴は何も持たないので 0（#102、ADR-066）
    [[nodiscard]] std::size_t memoryBytes() const noexcept override
    {
        return m_removed ? m_textureBytes : 0;
    }

    /// 新しいレイヤーの ID（実行する前は 0）
    [[nodiscard]] LayerId layer() const noexcept { return m_layer; }

private:
    LayerId m_source;
    std::string m_name;
    LayerReleaser m_releaser;
    LayerPixelWriter m_writer;
    std::size_t m_textureSet = 0;
    LayerId m_layer{};
    /// 複製する前の塗る対象
    LayerId m_previousActive{};
    /// 取り消している間、外したレイヤーを持つ
    std::optional<RemovedLayer> m_removed;
    std::size_t m_textureBytes = 0;
};

/// レイヤーを下のレイヤーと結合する（#210、ADR-064）。2 枚を、下のレイヤーの名前と設定を持つ新しい ID の
/// レイヤー 1 枚に置き換え、塗る対象にする。画素は、下に上を（上の不透明度とブレンドモードで）重ねたもの。
/// 取り消すと、元の 2 枚が同じ ID のまま戻る（テクスチャは render が持っておく）。合成するのはベースカラーだけ
class MergeLayerDownCommand final : public Command
{
public:
    MergeLayerDownCommand(LayerId upper, LayerReleaser releaser, LayerPixelWriter writer);
    /// 結合したまま捨てられたら元の 2 枚の、取り消したまま捨てられたら新しいレイヤーのテクスチャを手放すよう頼む
    ~MergeLayerDownCommand() override;

    MergeLayerDownCommand(const MergeLayerDownCommand&) = delete;
    MergeLayerDownCommand& operator=(const MergeLayerDownCommand&) = delete;
    MergeLayerDownCommand(MergeLayerDownCommand&&) = delete;
    MergeLayerDownCommand& operator=(MergeLayerDownCommand&&) = delete;

    [[nodiscard]] CommandType type() const noexcept override { return CommandType::MergeLayerDown; }

    /// 結合できなければ false（canMergeDown）。どちらかがベースカラーを確保していれば、writer.merge で
    /// 新しいレイヤーの画素を書くよう頼む
    [[nodiscard]] bool execute(Document& document) override;
    void undo(Document& document) override;
    void redo(Document& document) override;

    /// 元の 2 枚のテクスチャの大きさ（結合している間も render が持っておく GPU のメモリ。
    /// 取り消している間に持つ新しいレイヤーの分より小さくない）
    [[nodiscard]] std::size_t memoryBytes() const noexcept override { return m_textureBytes; }

    /// 新しいレイヤーの ID（実行する前は 0）
    [[nodiscard]] LayerId layer() const noexcept { return m_merged; }

private:
    LayerId m_upper;
    LayerReleaser m_releaser;
    LayerPixelWriter m_writer;
    std::size_t m_textureSet = 0;
    LayerId m_lower{};
    LayerId m_merged{};
    /// 結合する前の塗る対象
    LayerId m_previousActive{};
    /// 結合している間、外した元の 2 枚を持つ（上を先に外す）
    std::optional<RemovedLayer> m_removedUpper;
    std::optional<RemovedLayer> m_removedLower;
    /// 取り消している間、外した新しいレイヤーを持つ
    std::optional<RemovedLayer> m_removedMerged;
    std::size_t m_textureBytes = 0;
};

} // namespace ppa3d::core
