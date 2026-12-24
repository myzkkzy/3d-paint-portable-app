#include "app/PanelScrollArea.h"

#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QEvent>
#include <QFrame>
#include <QObject>
#include <QScrollBar>
#include <QSize>
#include <QSizePolicy>
#include <QWheelEvent>
#include <QWidget>

namespace ppa3d::app {

namespace {

/// 縮めたときの高さの最小（論理ピクセル）
constexpr int kMinimumHeight = 120;

} // namespace

// 並びは Qt の部品と同じ（最後が親）
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
PanelScrollArea::PanelScrollArea(QWidget* panel, QWidget* parent)
    : QScrollArea(parent)
{
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setWidgetResizable(true);
    setWidget(panel);
    // 縦は中身の高さより広げない。余った高さは、同じドックの領域のほかのパネルに回す（#201）
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);

    const auto watch = [this](QWidget* input) {
        input->setFocusPolicy(Qt::StrongFocus); // ホイールではフォーカスを取らない
        input->installEventFilter(this);
    };
    for (QAbstractSlider* slider : panel->findChildren<QAbstractSlider*>()) {
        watch(slider);
    }
    for (QAbstractSpinBox* spin : panel->findChildren<QAbstractSpinBox*>()) {
        watch(spin);
    }
}

QSize PanelScrollArea::sizeHint() const
{
    const QSize panel = widget()->sizeHint().expandedTo(widget()->minimumSize());
    return {widthFor(panel.width()), panel.height()};
}

QSize PanelScrollArea::minimumSizeHint() const
{
    return {widthFor(widget()->minimumSizeHint().width()), kMinimumHeight};
}

bool PanelScrollArea::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Wheel) {
        // QScrollArea は、中身のパネル自体とスクロールバーもこの関数で見張る。パネルの中の部品だけを止める
        const auto* input = qobject_cast<const QWidget*>(watched);
        if (input != nullptr && widget() != nullptr && widget()->isAncestorOf(input)
            && !input->hasFocus()) {
            // 種類は上で確かめた（QEvent は RTTI でなく type() で見分ける）
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
            wheelEvent(static_cast<QWheelEvent*>(event)); // 何も無い所で回したときと同じ
            event->accept();
            return true;
        }
    }
    return QScrollArea::eventFilter(watched, event);
}

int PanelScrollArea::widthFor(int panel_width) const
{
    return panel_width + verticalScrollBar()->sizeHint().width();
}

} // namespace ppa3d::app
