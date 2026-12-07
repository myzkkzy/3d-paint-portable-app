#include "app/ColorPicker.h"

#include <QColor>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QRect>
#include <QSizePolicy>

#include <algorithm>

namespace ppa3d::app {

namespace {

// 大きさ（論理ピクセル）
constexpr int kMinimumWidth = 160;
constexpr int kHeight = 180;
constexpr int kHueHeight = 18;
constexpr int kSpacing = 6;
constexpr double kMarkerRadius = 5.0;
constexpr double kHueMarkerHalfWidth = 3.0;
constexpr double kOuterLineWidth = 3.0;
constexpr double kInnerLineWidth = 1.5;

/// 色相の帯のグラデーションの区切り（赤・黄・緑・水色・青・紫・赤）
constexpr int kHueStops = 6;

/// position が first〜first+length のどこにあるか（0〜1 に収める）
float ratioAt(double position, int first, int length)
{
    if (length <= 1) {
        return 0.0F;
    }
    return static_cast<float>(std::clamp((position - first) / (length - 1), 0.0, 1.0));
}

/// ratioAt の逆
double positionAt(float ratio, int first, int length)
{
    return first + (static_cast<double>(ratio) * (length - 1));
}

} // namespace

ColorPicker::ColorPicker(QWidget* parent)
    : QWidget(parent)
{
    setMinimumWidth(kMinimumWidth);
    setFixedHeight(kHeight);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QColor ColorPicker::color() const
{
    return QColor::fromHsvF(m_hue, m_saturation, m_value);
}

void ColorPicker::setColor(const QColor& color)
{
    if (!color.isValid() || color.rgb() == this->color().rgb()) {
        return; // 同じ色なら、今の色相と彩度を残す
    }
    m_value = color.valueF();
    if (m_value > 0.0F) {
        m_saturation = color.hsvSaturationF();
    }
    if (color.hsvHueF() >= 0.0F) { // 無彩色では −1
        m_hue = color.hsvHueF();
    }
    update();
}

QRect ColorPicker::squareRect() const
{
    return {0, 0, width(), height() - kHueHeight - kSpacing};
}

QRect ColorPicker::hueRect() const
{
    return {0, height() - kHueHeight, width(), kHueHeight};
}

void ColorPicker::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);

    // 純色の上に、左へ白・下へ黒を重ねる（HSV の式と同じ結果になる）
    const QRect square = squareRect();
    painter.fillRect(square, QColor::fromHsvF(m_hue, 1.0F, 1.0F));
    QLinearGradient saturation(square.topLeft(), square.topRight());
    saturation.setColorAt(0.0, Qt::white);
    saturation.setColorAt(1.0, QColor::fromRgbF(1.0F, 1.0F, 1.0F, 0.0F));
    painter.fillRect(square, saturation);
    QLinearGradient value(square.topLeft(), square.bottomLeft());
    value.setColorAt(0.0, QColor::fromRgbF(0.0F, 0.0F, 0.0F, 0.0F));
    value.setColorAt(1.0, Qt::black);
    painter.fillRect(square, value);

    const QRect hue = hueRect();
    QLinearGradient hues(hue.topLeft(), hue.topRight());
    for (int i = 0; i <= kHueStops; ++i) {
        const float ratio = static_cast<float>(i) / static_cast<float>(kHueStops);
        hues.setColorAt(ratio, QColor::fromHsvF(ratio, 1.0F, 1.0F));
    }
    painter.fillRect(hue, hues);

    // 今の色の印。どの色の上でも見えるよう、黒い線の上に白い線を重ねる
    painter.setRenderHint(QPainter::Antialiasing);
    const QPointF marker(positionAt(m_saturation, square.left(), square.width()),
                         positionAt(1.0F - m_value, square.top(), square.height()));
    const double hue_x = positionAt(m_hue, hue.left(), hue.width());
    const QRectF hue_marker(QPointF(hue_x - kHueMarkerHalfWidth, hue.top() + 1.0),
                            QPointF(hue_x + kHueMarkerHalfWidth, hue.bottom()));
    for (const QPen& pen : {QPen(Qt::black, kOuterLineWidth), QPen(Qt::white, kInnerLineWidth)}) {
        painter.setPen(pen);
        painter.drawEllipse(marker, kMarkerRadius, kMarkerRadius);
        painter.drawRect(hue_marker);
    }
}

void ColorPicker::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    const QPoint position = event->position().toPoint();
    if (squareRect().contains(position)) {
        m_dragging = Part::Square;
    } else if (hueRect().contains(position)) {
        m_dragging = Part::Hue;
    }
    pick(event->position());
}

void ColorPicker::mouseMoveEvent(QMouseEvent* event)
{
    pick(event->position()); // 外へ出ても、端の値で追い続ける
}

void ColorPicker::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        m_dragging = Part::None;
    }
}

void ColorPicker::pick(const QPointF& position)
{
    if (m_dragging == Part::None) {
        return;
    }
    if (m_dragging == Part::Square) {
        const QRect square = squareRect();
        m_saturation = ratioAt(position.x(), square.left(), square.width());
        m_value = 1.0F - ratioAt(position.y(), square.top(), square.height());
    } else {
        const QRect hue = hueRect();
        m_hue = ratioAt(position.x(), hue.left(), hue.width());
    }
    update();
    emit colorChanged(color());
}

} // namespace ppa3d::app
