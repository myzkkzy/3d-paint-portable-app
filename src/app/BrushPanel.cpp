#include "app/BrushPanel.h"

#include "app/ColorPicker.h"
#include "core/Brush.h"
#include "core/Channel.h"
#include "core/ColorSpace.h"

#include <QCheckBox>
#include <QColor>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPalette>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include <glm/vec3.hpp>

#include <cmath>
#include <cstddef>

namespace ppa3d::app {

namespace {

/// 半径から直径にする倍率
constexpr float kDiameterPerRadius = 2.0F;
constexpr int kMinDiameter = static_cast<int>(core::kMinBrushRadius * kDiameterPerRadius);
constexpr int kMaxDiameter = static_cast<int>(core::kMaxBrushRadius * kDiameterPerRadius);
/// サイズのスライダーの段数
constexpr int kSizeSliderSteps = 1000;

constexpr int kPercent = 100;
/// 不透明度 0 では何も塗れないので選ばせない
constexpr int kMinOpacityPercent = 1;

constexpr int kSwatchWidth = 40;

/// サイズのスライダーの位置 ⇔ 直径（対数：どこでも同じ動かし方で同じ倍率だけ変わる）
int diameterAt(int slider_position)
{
    const double ratio = static_cast<double>(slider_position) / kSizeSliderSteps;
    return qRound(kMinDiameter * std::pow(static_cast<double>(kMaxDiameter) / kMinDiameter, ratio));
}

int sliderPositionFor(int diameter)
{
    return qRound(kSizeSliderSteps * std::log(static_cast<double>(diameter) / kMinDiameter)
                  / std::log(static_cast<double>(kMaxDiameter) / kMinDiameter));
}

QColor toDisplayColor(const glm::vec3& linear)
{
    const glm::vec3 srgb = core::linearToSrgb(linear);
    return QColor::fromRgbF(srgb.r, srgb.g, srgb.b).toRgb();
}

glm::vec3 toLinearColor(const QColor& color)
{
    return core::srgbToLinear(glm::vec3(color.redF(), color.greenF(), color.blueF()));
}

/// スライダーと数値の入力欄を横に並べた行
struct SliderRow
{
    QHBoxLayout* layout;
    QSlider* slider;
    QSpinBox* spin;
};

SliderRow createSliderRow(QWidget* parent)
{
    SliderRow row{.layout = new QHBoxLayout,
                  .slider = new QSlider(Qt::Horizontal, parent),
                  .spin = new QSpinBox(parent)};
    row.layout->addWidget(row.slider, 1);
    row.layout->addWidget(row.spin);
    return row;
}

/// スライダーと入力欄が同じ整数（minimum〜maximum）を表す行
SliderRow createLinkedRow(QWidget* parent, int minimum, int maximum, const QString& suffix)
{
    const SliderRow row = createSliderRow(parent);
    row.slider->setRange(minimum, maximum);
    row.spin->setRange(minimum, maximum);
    row.spin->setSuffix(suffix);
    QObject::connect(row.slider, &QSlider::valueChanged, row.spin, &QSpinBox::setValue);
    QObject::connect(row.spin, &QSpinBox::valueChanged, row.slider, &QSlider::setValue);
    return row;
}

SliderRow createPercentRow(QWidget* parent, int minimum)
{
    return createLinkedRow(parent, minimum, kPercent, BrushPanel::tr("%"));
}

/// スライダーと入力欄に、値を変えた通知を出さずに value を表示する
void showValue(QSlider* slider, QSpinBox* spin, int value)
{
    const QSignalBlocker slider_blocker(slider);
    const QSignalBlocker spin_blocker(spin);
    slider->setValue(value);
    spin->setValue(value);
}

void showPercent(QSlider* slider, QSpinBox* spin, float value)
{
    showValue(slider, spin, qRound(value * static_cast<float>(kPercent)));
}

/// 中の値 0〜1 の幅に対する、-1〜1 で見せる値の幅
constexpr float kSignedScale = 2.0F;

/// 高さは凹凸なので、平らを 0% として -100%〜100% で見せる（中の値は 0〜1 で平らは 0.5。ADR-074）
bool isSignedChannel(core::Channel channel)
{
    return channel == core::Channel::Height;
}

/// チャンネルの中の値（0〜1）を、欄に見せる値（-1〜1 または 0〜1）にする
float toShownValue(core::Channel channel, float value)
{
    return isSignedChannel(channel) ? (value * kSignedScale) - 1.0F : value;
}

/// 欄に見せる値を、チャンネルの中の値（0〜1）に戻す
float fromShownValue(core::Channel channel, float shown)
{
    return isSignedChannel(channel) ? (shown + 1.0F) / kSignedScale : shown;
}

/// チャンネルの欄の見出し
QString channelLabel(core::Channel channel)
{
    switch (channel) {
    case core::Channel::BaseColor:
        return BrushPanel::tr("Base Color");
    case core::Channel::Roughness:
        return BrushPanel::tr("Roughness");
    case core::Channel::Metallic:
        return BrushPanel::tr("Metallic");
    case core::Channel::Height:
        return BrushPanel::tr("Height");
    case core::Channel::Normal:
        return BrushPanel::tr("Normal");
    }
    return {};
}

} // namespace

BrushPanel::BrushPanel(QWidget* parent)
    : QWidget(parent)
    , m_colorPicker(new ColorPicker(this))
    , m_swatch(new QWidget(this))
    , m_hexEdit(new QLineEdit(this))
{
    m_swatch->setFixedWidth(kSwatchWidth);
    m_swatch->setAutoFillBackground(true);
    m_hexEdit->setObjectName("brushColorHex");
    m_hexEdit->setToolTip(tr("Color as #RRGGBB (sRGB)"));
    auto* color_row = new QHBoxLayout;
    color_row->addWidget(m_swatch);
    color_row->addWidget(m_hexEdit, 1);

    const SliderRow size = createSliderRow(this);
    m_sizeSlider = size.slider;
    m_sizeSpin = size.spin;
    m_sizeSlider->setRange(0, kSizeSliderSteps);
    m_sizeSpin->setRange(kMinDiameter, kMaxDiameter);
    m_sizeSpin->setSuffix(tr(" px"));
    m_sizeSpin->setObjectName("brushSize");
    m_sizeSpin->setToolTip(tr("Diameter of the brush on the screen ([ and ] change it)"));

    const SliderRow opacity = createPercentRow(this, kMinOpacityPercent);
    m_opacitySlider = opacity.slider;
    m_opacitySpin = opacity.spin;
    m_opacitySpin->setObjectName("brushOpacity");
    const SliderRow hardness = createPercentRow(this, 0);
    m_hardnessSlider = hardness.slider;
    m_hardnessSpin = hardness.spin;
    m_hardnessSpin->setObjectName("brushHardness");

    auto* form = new QFormLayout;
    form->addRow(tr("Color"), color_row);
    form->addRow(tr("Size"), size.layout);
    form->addRow(tr("Opacity"), opacity.layout);
    form->addRow(tr("Hardness"), hardness.layout);
    // 塗るチャンネル（#104、ADR-070）。チェックボックスを見出しの列に置き、値のスライダーをほかの行とそろえる
    createChannelRows(form);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_colorPicker);
    layout->addLayout(form);
    // 縦は中身の高さより広げない。同じドックの領域の余った高さは、下の Layers パネルに回す（#201）
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);

    setBrush(m_brush);

    connect(m_colorPicker, &ColorPicker::colorChanged, this, &BrushPanel::changeColor);
    connect(m_hexEdit, &QLineEdit::editingFinished, this, &BrushPanel::applyHexText);
    connect(m_sizeSlider, &QSlider::valueChanged, this, [this](int position) {
        m_sizeSpin->setValue(diameterAt(position));
    });
    connect(m_sizeSpin, &QSpinBox::valueChanged, this, [this](int diameter) {
        // 今の位置がその直径を表しているなら動かさない（丸めでスライダーが引っかからないように）
        if (diameterAt(m_sizeSlider->value()) != diameter) {
            const QSignalBlocker blocker(m_sizeSlider);
            m_sizeSlider->setValue(sliderPositionFor(diameter));
        }
        m_brush.radius = static_cast<float>(diameter) / kDiameterPerRadius;
        emit brushChanged(m_brush);
    });
    connect(m_opacitySpin, &QSpinBox::valueChanged, this, [this](int percent) {
        m_brush.opacity = static_cast<float>(percent) / static_cast<float>(kPercent);
        emit brushChanged(m_brush);
    });
    connect(m_hardnessSpin, &QSpinBox::valueChanged, this, [this](int percent) {
        m_brush.hardness = static_cast<float>(percent) / static_cast<float>(kPercent);
        emit brushChanged(m_brush);
    });
}

void BrushPanel::setBrush(const core::Brush& brush)
{
    m_brush = brush;
    const QColor color = toDisplayColor(brush.color);
    m_colorPicker->setColor(color);
    showColor(color);

    const QSignalBlocker slider_blocker(m_sizeSlider);
    const QSignalBlocker spin_blocker(m_sizeSpin);
    const int diameter = qRound(brush.radius * kDiameterPerRadius);
    m_sizeSpin->setValue(diameter);
    m_sizeSlider->setValue(sliderPositionFor(m_sizeSpin->value()));
    showPercent(m_opacitySlider, m_opacitySpin, brush.opacity);
    showPercent(m_hardnessSlider, m_hardnessSpin, brush.hardness);
    showChannels();
}

void BrushPanel::createChannelRows(QFormLayout* form)
{
    form->addRow(new QLabel(tr("Channels"), this));
    for (const core::Channel channel : core::kChannels) {
        const std::size_t index = core::channelIndex(channel);
        const QString name = QString::fromUtf8(core::channelName(channel));
        auto* check = new QCheckBox(channelLabel(channel), this);
        check->setObjectName(QStringLiteral("brushChannel_") + name);
        check->setToolTip(tr("Paint this channel with the brush"));
        m_channelChecks.at(index) = check;
        connect(check, &QCheckBox::toggled, this, [this, index](bool checked) {
            m_brush.channels.enabled.at(index) = checked;
            emit brushChanged(m_brush);
        });
        if (channel == core::Channel::BaseColor) {
            // ベースカラーは上の色で塗るので、値の欄は無い
            form->addRow(check, new QLabel(tr("Color above"), this));
        } else if (channel == core::Channel::Normal) {
            createNormalRows(form, check);
        } else {
            const SliderRow value = createPercentRow(this, isSignedChannel(channel) ? -kPercent : 0);
            value.spin->setObjectName(QStringLiteral("brushChannelValue_") + name);
            value.spin->setToolTip(tr("Value painted into this channel"));
            m_channelSliders.at(index) = value.slider;
            m_channelSpins.at(index) = value.spin;
            form->addRow(check, value.layout);
            connect(value.spin, &QSpinBox::valueChanged, this, [this, channel, index](int percent) {
                m_brush.channels.values.at(
                    index) = fromShownValue(channel,
                                            static_cast<float>(percent)
                                                / static_cast<float>(kPercent));
                emit brushChanged(m_brush);
            });
        }
    }
}

void BrushPanel::createNormalRows(QFormLayout* form, QCheckBox* check)
{
    const QString degrees = QStringLiteral("\u00B0");
    const SliderRow tilt = createLinkedRow(this, 0, static_cast<int>(core::kMaxNormalTilt), degrees);
    m_normalTiltSlider = tilt.slider;
    m_normalTiltSpin = tilt.spin;
    m_normalTiltSpin->setObjectName("brushNormalTilt");
    m_normalTiltSpin->setToolTip(tr("How far the painted normal leans. 0 paints it flat again"));
    form->addRow(check, tilt.layout);
    connect(m_normalTiltSpin, &QSpinBox::valueChanged, this, [this](int value) {
        m_brush.channels.normal.tilt = static_cast<float>(value);
        emit brushChanged(m_brush);
    });

    const SliderRow direction = createLinkedRow(this,
                                                0,
                                                static_cast<int>(core::kFullTurnDegrees) - 1,
                                                degrees);
    m_normalDirectionSlider = direction.slider;
    m_normalDirectionSpin = direction.spin;
    m_normalDirectionSpin->setObjectName("brushNormalDirection");
    m_normalDirectionSpin->setWrapping(true); // 359 の次は 0
    m_normalDirectionSpin->setToolTip(
        tr("Where the painted normal leans on the texture: 0 is right, 90 is up"));
    form->addRow(tr("Direction"), direction.layout);
    connect(m_normalDirectionSpin, &QSpinBox::valueChanged, this, [this](int value) {
        m_brush.channels.normal.direction = static_cast<float>(value);
        emit brushChanged(m_brush);
    });
}

void BrushPanel::showChannels()
{
    showValue(m_normalTiltSlider, m_normalTiltSpin, qRound(m_brush.channels.normal.tilt));
    showValue(m_normalDirectionSlider,
              m_normalDirectionSpin,
              qRound(m_brush.channels.normal.direction) % static_cast<int>(core::kFullTurnDegrees));
    for (const core::Channel channel : core::kChannels) {
        const std::size_t index = core::channelIndex(channel);
        if (QCheckBox* check = m_channelChecks.at(index); check != nullptr) {
            const QSignalBlocker blocker(check);
            check->setChecked(m_brush.channels.enabled.at(index));
        }
        QSlider* slider = m_channelSliders.at(index);
        QSpinBox* spin = m_channelSpins.at(index);
        if (slider != nullptr && spin != nullptr) {
            showPercent(slider, spin, toShownValue(channel, m_brush.channels.values.at(index)));
        }
    }
}

void BrushPanel::changeColor(const QColor& color)
{
    // 見えている 8bit の値（#RRGGBB）とちょうど同じ色で塗る
    const QColor rounded = QColor::fromRgb(color.rgb());
    showColor(rounded);
    m_brush.color = toLinearColor(rounded);
    emit brushChanged(m_brush);
}

void BrushPanel::applyHexText()
{
    static const QRegularExpression pattern(QStringLiteral("^\\s*#?([0-9a-fA-F]{6})\\s*$"));
    const QRegularExpressionMatch match = pattern.match(m_hexEdit->text());
    const QColor current = toDisplayColor(m_brush.color);
    const QColor color = match.hasMatch()
                             ? QColor::fromString(QStringLiteral("#") + match.captured(1))
                             : current;
    if (color.rgb() == current.rgb()) {
        showColor(current); // 読めない・変わらない。表記だけそろえる
        return;
    }
    m_colorPicker->setColor(color);
    changeColor(color);
}

void BrushPanel::showColor(const QColor& color)
{
    QPalette palette = m_swatch->palette();
    palette.setColor(QPalette::Window, color);
    m_swatch->setPalette(palette);
    m_hexEdit->setText(color.name(QColor::HexRgb).toUpper());
}

} // namespace ppa3d::app
