#pragma once

// 色を選ぶ部品（#84、ADR-046）：彩度（横）と明度（縦）の四角と、その下の色相の帯
//   QColorDialog はカスタムカラーをレジストリに書く（N-01 に反する）ので使わない。
//   色はすべて sRGB（画面で見る値）。リニアへの変換は BrushPanel が行う

#include <QColor>
#include <QWidget>

#include <cstdint>

class QMouseEvent;
class QPaintEvent;

namespace ppa3d::app {

class ColorPicker : public QWidget
{
    Q_OBJECT

public:
    explicit ColorPicker(QWidget* parent = nullptr);

    [[nodiscard]] QColor color() const;
    /// 色を表示する（colorChanged は出さない）。無彩色なら前の色相を、黒なら前の彩度も残す
    void setColor(const QColor& color);

    /// 彩度と明度の四角・色相の帯の範囲
    [[nodiscard]] QRect squareRect() const;
    [[nodiscard]] QRect hueRect() const;

signals:
    /// 利用者が色を変えた（ドラッグの間も出す）
    void colorChanged(const QColor& color);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    /// どちらをドラッグしているか
    enum class Part : std::uint8_t { None, Square, Hue };

    void pick(const QPointF& position);

    // 色相・彩度・明度（0〜1）。RGB で持つと、黒や灰色を通ったときに色相が失われる
    float m_hue = 0.0F;
    float m_saturation = 0.0F;
    float m_value = 0.0F;
    Part m_dragging = Part::None;
};

} // namespace ppa3d::app
