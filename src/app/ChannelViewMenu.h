#pragma once

// 「表示 > チャンネル」のメニュー（#105、F-27、ADR-071）
//   マテリアル（陰を付けた今の表示）か、1 チャンネルだけの表示を選ぶ。選べるのはどれか 1 つ。
//   選んだ表示は settings.ini に残さない（起動したときはいつもマテリアル）

#include "core/Channel.h"

#include <QMenu>
#include <QString>

#include <array>
#include <optional>

class QAction;

namespace ppa3d::app {

class ChannelViewMenu : public QMenu
{
    Q_OBJECT

public:
    explicit ChannelViewMenu(QWidget* parent = nullptr);

    /// 表示しているチャンネル（空ならマテリアル）
    [[nodiscard]] std::optional<core::Channel> channel() const noexcept { return m_channel; }
    /// channel を選んだ状態にする（channelChanged は出さない）
    void setChannel(std::optional<core::Channel> channel);

    /// ステータスバーに出す、表示の説明（"Channel: Roughness" など）。マテリアルなら空
    [[nodiscard]] static QString statusText(std::optional<core::Channel> channel);
    /// チャンネルの表示名（翻訳する）
    [[nodiscard]] static QString channelLabel(core::Channel channel);

signals:
    /// 利用者が表示を選び直した
    void channelChanged(std::optional<core::Channel> channel);

private:
    /// 空ならマテリアル。core::Channel の順の後に、マテリアルの 1 つ
    [[nodiscard]] QAction* actionFor(std::optional<core::Channel> channel) const;

    std::optional<core::Channel> m_channel;
    /// マテリアルと、core::kChannels の順のチャンネル（親子関係で所有する）
    QAction* m_materialAction = nullptr;
    std::array<QAction*, core::kChannelCount> m_channelActions{};
};

} // namespace ppa3d::app
