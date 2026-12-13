#pragma once

// レイヤーの操作のコマンド（#90、F-11、ADR-040、ADR-054）
//   レイヤーの追加・削除・不透明度・表示切替・ブレンドモード（#92）・名前・ロック・並べ替え（#93、F-40、ADR-063）を、
//   Undo の履歴に入れる操作にする。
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

    /// 消したレイヤーの確保済みのチャンネルのテクスチャの大きさ（render が持っておく GPU のメモリ）
    [[nodiscard]] std::size_t memoryBytes() const noexcept override { return m_textureBytes; }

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

} // namespace ppa3d::core
