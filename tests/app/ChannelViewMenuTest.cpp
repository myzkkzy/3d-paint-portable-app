// 「表示 > チャンネル」のメニュー（#105、ADR-071）。画面は出さない（QT_QPA_PLATFORM=offscreen。tests/CMakeLists.txt）

#include "app/ChannelViewMenu.h"
#include "core/Channel.h"

#include <gtest/gtest.h>

#include <QAction>
#include <QObject>
#include <QString>

#include <optional>
#include <vector>

namespace {

using ppa3d::app::ChannelViewMenu;
using ppa3d::core::Channel;

QAction* findAction(const ChannelViewMenu& menu, const QString& name)
{
    auto* action = menu.findChild<QAction*>(name);
    EXPECT_NE(action, nullptr) << name.toStdString();
    return action;
}

TEST(ChannelViewMenuTest, StartsWithTheMaterial)
{
    const ChannelViewMenu menu;
    EXPECT_FALSE(menu.channel().has_value());
    EXPECT_TRUE(findAction(menu, "viewChannel_material")->isChecked());
    EXPECT_TRUE(ChannelViewMenu::statusText(std::nullopt).isEmpty());
}

TEST(ChannelViewMenuTest, ChoosingAChannelShowsOnlyThatOne)
{
    ChannelViewMenu menu;
    std::vector<std::optional<Channel>> changes;
    QObject::connect(&menu,
                     &ChannelViewMenu::channelChanged,
                     &menu,
                     [&changes](std::optional<Channel> channel) { changes.push_back(channel); });

    findAction(menu, "viewChannel_roughness")->trigger();
    EXPECT_EQ(menu.channel(), Channel::Roughness);
    EXPECT_FALSE(findAction(menu, "viewChannel_material")->isChecked());
    // 同じものを選び直しても知らせない
    findAction(menu, "viewChannel_roughness")->trigger();
    findAction(menu, "viewChannel_normal")->trigger();
    findAction(menu, "viewChannel_material")->trigger();

    const std::vector<std::optional<Channel>> expected{Channel::Roughness,
                                                       Channel::Normal,
                                                       std::nullopt};
    EXPECT_EQ(changes, expected);
    EXPECT_FALSE(menu.channel().has_value());
}

TEST(ChannelViewMenuTest, EveryChannelHasAnEntryAndAStatusText)
{
    const ChannelViewMenu menu;
    for (const Channel channel : ppa3d::core::kChannels) {
        const QString name = QString::fromUtf8(ppa3d::core::channelName(channel));
        EXPECT_NE(menu.findChild<QAction*>("viewChannel_" + name), nullptr) << name.toStdString();
        EXPECT_EQ(ChannelViewMenu::statusText(channel),
                  "Channel: " + ChannelViewMenu::channelLabel(channel));
    }
}

TEST(ChannelViewMenuTest, SetChannelChecksWithoutNotifying)
{
    ChannelViewMenu menu;
    int notified = 0;
    QObject::connect(&menu, &ChannelViewMenu::channelChanged, &menu, [&notified] { ++notified; });

    menu.setChannel(Channel::Height);

    EXPECT_EQ(menu.channel(), Channel::Height);
    EXPECT_TRUE(findAction(menu, "viewChannel_height")->isChecked());
    EXPECT_EQ(notified, 0);
}

} // namespace
