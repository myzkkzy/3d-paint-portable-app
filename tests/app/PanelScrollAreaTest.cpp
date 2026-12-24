// ドックに置くパネルのスクロール（#109、ADR-075）。画面は出さない（QT_QPA_PLATFORM=offscreen。tests/CMakeLists.txt）

#include "app/PanelScrollArea.h"

#include <gtest/gtest.h>

#include <QApplication>
#include <QCoreApplication>
#include <QPoint>
#include <QPointF>
#include <QScrollBar>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWidget>

namespace {

using ppa3d::app::PanelScrollArea;

constexpr int kStartValue = 50;
constexpr int kPanelHeight = 600;
constexpr int kAreaHeight = 200;
constexpr int kAreaWidth = 200;

/// input の上でホイールを 1 段下へ回す
void wheelDown(QWidget& input)
{
    constexpr int kWheelStep = -120;
    const QPointF position(input.rect().center());
    QWheelEvent event(position,
                      input.mapToGlobal(position),
                      QPoint(),
                      QPoint(0, kWheelStep),
                      Qt::NoButton,
                      Qt::NoModifier,
                      Qt::NoScrollPhase,
                      false);
    QCoreApplication::sendEvent(&input, &event);
}

} // namespace

TEST(PanelScrollAreaTest, WheelScrollsInsteadOfChangingAnUnfocusedValue)
{
    auto* panel = new QWidget;
    panel->setMinimumHeight(kPanelHeight);
    auto* layout = new QVBoxLayout(panel);
    auto* spin = new QSpinBox(panel);
    auto* other = new QSpinBox(panel);
    layout->addWidget(spin);
    layout->addWidget(other);
    spin->setValue(kStartValue);

    PanelScrollArea area(panel);
    area.resize(kAreaWidth, kAreaHeight);
    area.show();
    area.activateWindow();
    QApplication::processEvents();
    EXPECT_GE(area.sizeHint().height(), kPanelHeight);
    EXPECT_LT(area.minimumSizeHint().height(), kAreaHeight);
    ASSERT_GT(area.verticalScrollBar()->maximum(), 0);

    other->setFocus();
    wheelDown(*spin);
    EXPECT_EQ(spin->value(), kStartValue);
    EXPECT_GT(area.verticalScrollBar()->value(), 0);

    // 選んでいる欄では、今までどおり値を変える
    spin->setFocus();
    ASSERT_TRUE(spin->hasFocus());
    wheelDown(*spin);
    EXPECT_LT(spin->value(), kStartValue);
}
