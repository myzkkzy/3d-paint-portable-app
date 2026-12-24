// ブラシの設定パネル（#84、ADR-046）と、塗るチャンネルの欄（#104、ADR-070）。画面は出さない（QT_QPA_PLATFORM=offscreen。tests/CMakeLists.txt）

#include "app/BrushPanel.h"
#include "app/ColorPicker.h"
#include "core/Brush.h"
#include "core/Channel.h"
#include "core/ColorSpace.h"

#include <gtest/gtest.h>

#include <QApplication>
#include <QCheckBox>
#include <QColor>
#include <QCoreApplication>
#include <QLineEdit>
#include <QMouseEvent>
#include <QObject>
#include <QPointF>
#include <QSpinBox>

#include <glm/vec3.hpp>

#include <vector>

namespace {

using ppa3d::app::BrushPanel;
using ppa3d::app::ColorPicker;
using ppa3d::core::Brush;
using ppa3d::core::Channel;
using ppa3d::core::channelIndex;

constexpr float kTolerance = 1e-5F;
constexpr int kPickerWidth = 200;

/// panel の brushChanged を集める
std::vector<Brush> collectChanges(BrushPanel& panel, const auto& operation)
{
    std::vector<Brush> changes;
    const QMetaObject::Connection connection = QObject::connect(&panel,
                                                                &BrushPanel::brushChanged,
                                                                [&changes](const Brush& brush) {
                                                                    changes.push_back(brush);
                                                                });
    operation();
    QObject::disconnect(connection);
    return changes;
}

/// name の数値の欄を value にしたときの brushChanged
std::vector<Brush> enterValue(BrushPanel& panel, const char* name, int value)
{
    return collectChanges(panel, [&] { panel.findChild<QSpinBox*>(name)->setValue(value); });
}

/// 16 進の色の欄に text を入れて確定したときの brushChanged
std::vector<Brush> enterHex(BrushPanel& panel, const QString& text)
{
    auto* edit = panel.findChild<QLineEdit*>("brushColorHex");
    edit->setText(text);
    return collectChanges(panel, [&] { emit edit->editingFinished(); });
}

QString hexText(const BrushPanel& panel)
{
    return panel.findChild<QLineEdit*>("brushColorHex")->text();
}

void sendMouse(QWidget& widget, QEvent::Type type, QPointF position)
{
    const bool released = type == QEvent::MouseButtonRelease;
    QMouseEvent event(type,
                      position,
                      widget.mapToGlobal(position),
                      type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                      released ? Qt::NoButton : Qt::LeftButton,
                      Qt::NoModifier);
    QCoreApplication::sendEvent(&widget, &event);
}

void click(QWidget& widget, QPointF position)
{
    sendMouse(widget, QEvent::MouseButtonPress, position);
    sendMouse(widget, QEvent::MouseButtonRelease, position);
}

} // namespace

TEST(BrushPanelTest, ShowsTheBrushWithoutChangingIt)
{
    BrushPanel panel;
    const Brush brush{.radius = 12.3F,
                      .color = glm::vec3(1.0F, 0.0F, 0.5F),
                      .opacity = 0.333F,
                      .hardness = 0.666F};
    EXPECT_TRUE(collectChanges(panel, [&] { panel.setBrush(brush); }).empty());
    EXPECT_EQ(panel.findChild<QSpinBox*>("brushSize")->value(), 25); // 直径
    EXPECT_EQ(panel.findChild<QSpinBox*>("brushOpacity")->value(), 33);
    EXPECT_EQ(panel.findChild<QSpinBox*>("brushHardness")->value(), 67);
    // リニアの 0.5 は sRGB で 188（BC）
    EXPECT_EQ(hexText(panel), "#FF00BC");
    EXPECT_EQ(panel.brush().radius, brush.radius);
}

TEST(BrushPanelTest, SizeChangesOnlyTheRadius)
{
    BrushPanel panel;
    const Brush brush{.radius = 12.3F,
                      .color = glm::vec3(0.1F),
                      .opacity = 0.333F,
                      .hardness = 0.5F};
    panel.setBrush(brush);
    constexpr int kDiameter = 101;
    const auto changes = enterValue(panel, "brushSize", kDiameter);
    ASSERT_EQ(changes.size(), 1U);
    EXPECT_FLOAT_EQ(changes.at(0).radius, 50.5F);
    EXPECT_EQ(changes.at(0).opacity, brush.opacity); // 33% に丸めない
    EXPECT_EQ(changes.at(0).color, brush.color);
}

TEST(BrushPanelTest, OpacityAndHardnessArePercentages)
{
    BrushPanel panel;
    constexpr int kOpacityPercent = 20;
    constexpr int kHardnessPercent = 100;
    const auto opacity = enterValue(panel, "brushOpacity", kOpacityPercent);
    ASSERT_EQ(opacity.size(), 1U);
    EXPECT_FLOAT_EQ(opacity.at(0).opacity, 0.2F);
    const auto hardness = enterValue(panel, "brushHardness", kHardnessPercent);
    ASSERT_EQ(hardness.size(), 1U);
    EXPECT_FLOAT_EQ(hardness.at(0).hardness, 1.0F);
}

TEST(BrushPanelTest, HexColorIsConvertedToLinear)
{
    BrushPanel panel;
    const auto changes = enterHex(panel, " ff8000 ");
    ASSERT_EQ(changes.size(), 1U);
    constexpr float kOrangeGreen = 128.0F / 255.0F;
    EXPECT_NEAR(changes.at(0).color.r, 1.0F, kTolerance);
    EXPECT_NEAR(changes.at(0).color.g, ppa3d::core::srgbToLinear(kOrangeGreen), kTolerance);
    EXPECT_NEAR(changes.at(0).color.b, 0.0F, kTolerance);
    EXPECT_EQ(panel.findChild<ColorPicker*>()->color().name(), "#ff8000");
}

TEST(BrushPanelTest, UnreadableHexTextKeepsTheColor)
{
    BrushPanel panel;
    ASSERT_EQ(enterHex(panel, "#FF8000").size(), 1U);
    EXPECT_TRUE(enterHex(panel, "orange").empty());
    EXPECT_EQ(hexText(panel), "#FF8000");
}

TEST(BrushPanelTest, PickingAColorChangesTheBrush)
{
    BrushPanel panel;
    auto* picker = panel.findChild<ColorPicker*>();
    picker->resize(kPickerWidth, picker->height());
    // 四角の右上は純色。最初の色相は赤
    const auto changes = collectChanges(panel,
                                        [&] { click(*picker, picker->squareRect().topRight()); });
    ASSERT_EQ(changes.size(), 1U);
    EXPECT_NEAR(changes.at(0).color.r, 1.0F, kTolerance);
    EXPECT_NEAR(changes.at(0).color.g, 0.0F, kTolerance);
    EXPECT_EQ(hexText(panel), "#FF0000");
}

TEST(ColorPickerTest, KeepsTheHueThroughBlackAndGray)
{
    ColorPicker picker;
    picker.resize(kPickerWidth, picker.height());
    picker.setColor(QColor(Qt::blue));
    picker.setColor(QColor(Qt::black));
    // 黒から明るくすると、前の青に戻る
    click(picker, picker.squareRect().topRight());
    EXPECT_EQ(picker.color().name(), "#0000ff");
}

TEST(ColorPickerTest, DraggingOutsideStaysAtTheEdge)
{
    ColorPicker picker;
    picker.resize(kPickerWidth, picker.height());
    picker.setColor(QColor(Qt::green));
    sendMouse(picker, QEvent::MouseButtonPress, picker.squareRect().center());
    constexpr QPointF kOutside(-50.0, -50.0);
    sendMouse(picker, QEvent::MouseMove, kOutside);
    EXPECT_EQ(picker.color().name(), "#ffffff"); // 左上
    // 四角から始めたドラッグは、色相の帯の上に来ても色相を変えない
    sendMouse(picker, QEvent::MouseMove, picker.hueRect().bottomRight());
    EXPECT_EQ(picker.color().name(), "#000000");
    sendMouse(picker, QEvent::MouseMove, picker.squareRect().topRight());
    EXPECT_EQ(picker.color().name(), "#00ff00");
    sendMouse(picker, QEvent::MouseButtonRelease, picker.squareRect().topRight());
}

int main(int argc, char** argv)
{
    const QApplication app(argc, argv); // ウィジェットより先に要る
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

TEST(BrushPanelTest, ChannelsCanBeSelectedAndGivenValues)
{
    BrushPanel panel;
    // 既定はベースカラーだけ
    auto* base_color = panel.findChild<QCheckBox*>("brushChannel_baseColor");
    auto* roughness = panel.findChild<QCheckBox*>("brushChannel_roughness");
    ASSERT_NE(base_color, nullptr);
    ASSERT_NE(roughness, nullptr);
    EXPECT_TRUE(base_color->isChecked());
    EXPECT_FALSE(roughness->isChecked());
    EXPECT_EQ(panel.findChild<QSpinBox*>("brushChannelValue_roughness")->value(), 50);
    EXPECT_EQ(panel.findChild<QSpinBox*>("brushChannelValue_metallic")->value(), 0);

    const auto checked = collectChanges(panel, [&] { roughness->setChecked(true); });
    ASSERT_EQ(checked.size(), 1U);
    EXPECT_TRUE(checked.at(0).channels.enabled.at(channelIndex(Channel::Roughness)));
    EXPECT_TRUE(checked.at(0).channels.enabled.at(channelIndex(Channel::BaseColor)));

    constexpr int kPercent = 30;
    const auto valued = enterValue(panel, "brushChannelValue_roughness", kPercent);
    ASSERT_EQ(valued.size(), 1U);
    EXPECT_NEAR(valued.at(0).channels.values.at(channelIndex(Channel::Roughness)), 0.3F, kTolerance);

    // setBrush は通知を出さずに表示だけを変える
    Brush brush;
    brush.channels.enabled.at(channelIndex(Channel::BaseColor)) = false;
    brush.channels.enabled.at(channelIndex(Channel::Height)) = true;
    constexpr float kHeight = 0.8F;
    brush.channels.values.at(channelIndex(Channel::Height)) = kHeight;
    EXPECT_TRUE(collectChanges(panel, [&] { panel.setBrush(brush); }).empty());
    EXPECT_FALSE(base_color->isChecked());
    EXPECT_TRUE(panel.findChild<QCheckBox*>("brushChannel_height")->isChecked());
    EXPECT_EQ(panel.findChild<QSpinBox*>("brushChannelValue_height")->value(), 60); // 0.8 → 60%
}

TEST(BrushPanelTest, NormalHasATiltAndADirection)
{
    BrushPanel panel;
    auto* normal = panel.findChild<QCheckBox*>("brushChannel_normal");
    auto* tilt = panel.findChild<QSpinBox*>("brushNormalTilt");
    auto* direction = panel.findChild<QSpinBox*>("brushNormalDirection");
    ASSERT_NE(normal, nullptr);
    ASSERT_NE(tilt, nullptr);
    ASSERT_NE(direction, nullptr);
    EXPECT_FALSE(normal->isChecked());
    EXPECT_EQ(tilt->value(), 30);
    EXPECT_EQ(tilt->maximum(), 80);
    EXPECT_EQ(direction->value(), 0);
    EXPECT_EQ(direction->maximum(), 359);
    EXPECT_TRUE(direction->wrapping());

    const auto checked = collectChanges(panel, [&] { normal->setChecked(true); });
    ASSERT_EQ(checked.size(), 1U);
    EXPECT_TRUE(checked.at(0).channels.enabled.at(channelIndex(Channel::Normal)));
    const auto tilted = enterValue(panel, "brushNormalTilt", 45);
    ASSERT_EQ(tilted.size(), 1U);
    EXPECT_NEAR(tilted.at(0).channels.normal.tilt, 45.0F, kTolerance);
    const auto turned = enterValue(panel, "brushNormalDirection", 90);
    ASSERT_EQ(turned.size(), 1U);
    EXPECT_NEAR(turned.at(0).channels.normal.direction, 90.0F, kTolerance);
    EXPECT_NEAR(turned.at(0).channels.normal.tilt, 45.0F, kTolerance);

    // setBrush は通知を出さずに表示だけを変える
    Brush brush;
    constexpr ppa3d::core::NormalDirection kShown{.direction = 270.0F, .tilt = 10.0F};
    brush.channels.normal = kShown;
    EXPECT_TRUE(collectChanges(panel, [&] { panel.setBrush(brush); }).empty());
    EXPECT_EQ(tilt->value(), 10);
    EXPECT_EQ(direction->value(), 270);
    EXPECT_FALSE(normal->isChecked());
}

TEST(BrushPanelTest, HeightIsShownFromMinusToPlusHundredPercent)
{
    // 高さは凹凸なので、平ら（0.5）を 0% とし、-100%〜100% で見せる（ADR-074）
    BrushPanel panel;
    auto* height = panel.findChild<QSpinBox*>("brushChannelValue_height");
    ASSERT_NE(height, nullptr);
    EXPECT_EQ(height->minimum(), -100);
    EXPECT_EQ(height->maximum(), 100);
    EXPECT_EQ(height->value(), 0); // 既定は平ら
    constexpr int kLow = -50;
    const auto lowered = enterValue(panel, "brushChannelValue_height", kLow);
    ASSERT_EQ(lowered.size(), 1U);
    EXPECT_NEAR(lowered.at(0).channels.values.at(channelIndex(Channel::Height)), 0.25F, kTolerance);
    constexpr int kHigh = 100;
    const auto raised = enterValue(panel, "brushChannelValue_height", kHigh);
    ASSERT_EQ(raised.size(), 1U);
    EXPECT_NEAR(raised.at(0).channels.values.at(channelIndex(Channel::Height)), 1.0F, kTolerance);
    // ほかのチャンネルは 0%〜100% のまま
    EXPECT_EQ(panel.findChild<QSpinBox*>("brushChannelValue_roughness")->minimum(), 0);
}
