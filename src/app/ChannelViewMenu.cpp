#include "app/ChannelViewMenu.h"

#include <QAction>
#include <QActionGroup>

namespace ppa3d::app {

ChannelViewMenu::ChannelViewMenu(QWidget* parent)
    : QMenu(tr("&Channel"), parent)
{
    setObjectName("viewChannelMenu");
    auto* group = new QActionGroup(this); // 1 つだけ選べる
    const auto add = [this, group](const QString& text, std::optional<core::Channel> channel) {
        QAction* action = addAction(text);
        action->setCheckable(true);
        action->setObjectName(QStringLiteral("viewChannel_")
                              + (channel ? QString::fromUtf8(core::channelName(*channel))
                                         : QStringLiteral("material")));
        group->addAction(action);
        connect(action, &QAction::triggered, this, [this, channel] {
            if (m_channel != channel) {
                m_channel = channel;
                emit channelChanged(channel);
            }
        });
        return action;
    };
    m_materialAction = add(tr("&Material"), std::nullopt);
    addSeparator();
    // メニューに並べる文字（アクセラレータ付き）。表示名は channelLabel
    const std::array<QString, core::kChannelCount> texts{tr("&Base Color"),
                                                         tr("&Roughness"),
                                                         tr("M&etallic"),
                                                         tr("&Height"),
                                                         tr("&Normal")};
    for (const core::Channel channel : core::kChannels) {
        const std::size_t index = core::channelIndex(channel);
        m_channelActions.at(index) = add(texts.at(index), channel);
    }
    m_materialAction->setChecked(true);
}

void ChannelViewMenu::setChannel(std::optional<core::Channel> channel)
{
    m_channel = channel;
    actionFor(channel)->setChecked(true);
}

QAction* ChannelViewMenu::actionFor(std::optional<core::Channel> channel) const
{
    return channel ? m_channelActions.at(core::channelIndex(*channel)) : m_materialAction;
}

QString ChannelViewMenu::statusText(std::optional<core::Channel> channel)
{
    return channel ? tr("Channel: %1").arg(channelLabel(*channel)) : QString();
}

QString ChannelViewMenu::channelLabel(core::Channel channel)
{
    switch (channel) {
    case core::Channel::BaseColor:
        return tr("Base Color");
    case core::Channel::Roughness:
        return tr("Roughness");
    case core::Channel::Metallic:
        return tr("Metallic");
    case core::Channel::Height:
        return tr("Height");
    case core::Channel::Normal:
        return tr("Normal");
    }
    return {};
}

} // namespace ppa3d::app
