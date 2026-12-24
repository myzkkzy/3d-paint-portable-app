#pragma once

// ブラシの設定パネル（#84、F-04、ADR-046）：色・サイズ・不透明度・硬さと、塗るチャンネル（#104、F-25、ADR-070）
//   大きさは直径（画面の論理ピクセル）、不透明度と硬さは百分率、色は sRGB で見せる。
//   core::Brush（半径・0〜1・リニア）との変換はここで行う。
//   塗るチャンネルはいくつでも選べる。ラフネス・メタリック・高さは塗る値を百分率で、
//   法線は傾きと傾く向きを度で見せる（#109、ADR-075）

#include "core/Brush.h"
#include "core/Channel.h"

#include <QWidget>

#include <array>

class QCheckBox;
class QColor;
class QFormLayout;
class QLineEdit;
class QSlider;
class QSpinBox;

namespace ppa3d::app {

class ColorPicker;

class BrushPanel : public QWidget
{
    Q_OBJECT

public:
    explicit BrushPanel(QWidget* parent = nullptr);

    [[nodiscard]] const core::Brush& brush() const noexcept { return m_brush; }
    /// brush を表示する（brushChanged は出さない）
    void setBrush(const core::Brush& brush);

signals:
    /// 利用者が設定を変えた（ドラッグの間も出す）
    void brushChanged(const core::Brush& brush);

private:
    void changeColor(const QColor& color);
    /// 入力した 16 進の色を使う。読めなければ今の色に戻す
    void applyHexText();
    void showColor(const QColor& color);
    /// 塗るチャンネルの欄（チェックボックスと値）を作って form に並べる
    void createChannelRows(QFormLayout* form);
    /// 法線の傾きと傾く向きの欄を作って form に並べる。check は法線のチェックボックス
    void createNormalRows(QFormLayout* form, QCheckBox* check);
    /// m_brush の塗るチャンネルを表示する（通知は出さない）
    void showChannels();

    /// 表示の丸め（整数の百分率など）で変えていない項目の値が変わらないよう、元の値を持つ
    core::Brush m_brush;
    // 部品は親子関係で所有する
    ColorPicker* m_colorPicker = nullptr;
    QWidget* m_swatch = nullptr; ///< 今の色の見本
    QLineEdit* m_hexEdit = nullptr;
    QSlider* m_sizeSlider = nullptr; ///< 位置は直径の対数（小さいほうを細かく選べる）
    QSpinBox* m_sizeSpin = nullptr;
    QSlider* m_opacitySlider = nullptr;
    QSpinBox* m_opacitySpin = nullptr;
    QSlider* m_hardnessSlider = nullptr;
    QSpinBox* m_hardnessSpin = nullptr;
    /// チャンネルごとの欄（channelIndex の順）。
    /// ベースカラーは上の色で、法線は下の傾きと向きで塗るので、値の欄は nullptr
    std::array<QCheckBox*, core::kChannelCount> m_channelChecks{};
    std::array<QSlider*, core::kChannelCount> m_channelSliders{};
    std::array<QSpinBox*, core::kChannelCount> m_channelSpins{};
    QSlider* m_normalTiltSlider = nullptr;
    QSpinBox* m_normalTiltSpin = nullptr;
    QSlider* m_normalDirectionSlider = nullptr;
    QSpinBox* m_normalDirectionSpin = nullptr;
};

} // namespace ppa3d::app
