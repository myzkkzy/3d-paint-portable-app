#include "app/LayerPanel.h"

#include "core/Document.h"
#include "core/Image.h"

#include <QAbstractItemView>
#include <QAction>
#include <QColor>
#include <QComboBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPainter>
#include <QPixmap>
#include <QRect>
#include <QRgb>
#include <QSignalBlocker>
#include <QSize>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVariant>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <utility>
#include <vector>

namespace ppa3d::app {

namespace {

/// サムネイルの表示の大きさ（論理ピクセル）
constexpr int kThumbnailDisplaySize = 48;
/// 透明な所に描く市松模様の 1 マス
constexpr int kCheckerSize = 6;
constexpr QRgb kCheckerLight = 0xFFFFFFFF;
constexpr QRgb kCheckerDark = 0xFFCCCCCC;
constexpr int kPercentMax = 100;
constexpr float kPercentScale = 100.0F;
/// 一覧の行に覚えておくレイヤーの ID
constexpr int kLayerIdRole = Qt::UserRole;

int toPercent(float opacity)
{
    return static_cast<int>(std::lround(opacity * kPercentScale));
}

float fromPercent(int percent)
{
    return static_cast<float>(percent) / kPercentScale;
}

core::LayerId layerOf(const QListWidgetItem* item)
{
    return item != nullptr ? core::LayerId{item->data(kLayerIdRole).toUInt()} : core::LayerId{};
}

} // namespace

LayerPanel::LayerPanel(QWidget* parent)
    : QWidget(parent)
    , m_list(new QListWidget(this))
    , m_blendMode(new QComboBox(this))
    , m_opacitySlider(new QSlider(Qt::Horizontal, this))
    , m_opacitySpin(new QSpinBox(this))
    , m_addButton(new QToolButton(this))
    , m_deleteButton(new QToolButton(this))
{
    auto* layout = new QVBoxLayout(this);
    // 余った高さは一覧に回す（右のドックで Brush パネルと並ぶとき。#201）
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);

    m_list->setObjectName("layerList");
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setIconSize(QSize(kThumbnailDisplaySize, kThumbnailDisplaySize));
    layout->addWidget(m_list, 1);

    // 並びは core::BlendMode の順（項目の番号がそのまま値）
    auto* blend_row = new QHBoxLayout;
    auto* blend_label = new QLabel(tr("Blend"), this);
    m_blendMode->setObjectName("layerBlendMode");
    m_blendMode->addItems({tr("Normal"), tr("Multiply"), tr("Screen"), tr("Overlay"), tr("Add")});
    blend_label->setBuddy(m_blendMode);
    blend_row->addWidget(blend_label);
    blend_row->addWidget(m_blendMode, 1);
    layout->addLayout(blend_row);

    auto* opacity_row = new QHBoxLayout;
    auto* opacity_label = new QLabel(tr("Opacity"), this);
    m_opacitySlider->setObjectName("layerOpacitySlider");
    m_opacitySlider->setRange(0, kPercentMax);
    m_opacitySpin->setObjectName("layerOpacity");
    m_opacitySpin->setRange(0, kPercentMax);
    m_opacitySpin->setSuffix(tr("%"));
    // 打っている途中の値で履歴に入れないよう、確定したときだけ値を変える
    m_opacitySpin->setKeyboardTracking(false);
    opacity_label->setBuddy(m_opacitySpin);
    opacity_row->addWidget(opacity_label);
    opacity_row->addWidget(m_opacitySlider, 1);
    opacity_row->addWidget(m_opacitySpin);
    layout->addLayout(opacity_row);

    auto* button_row = new QHBoxLayout;
    button_row->addWidget(m_addButton);
    button_row->addWidget(m_deleteButton);
    button_row->addStretch(1);
    layout->addLayout(button_row);

    connect(m_list, &QListWidget::currentItemChanged, this, &LayerPanel::handleCurrentItemChanged);
    connect(m_list, &QListWidget::itemChanged, this, &LayerPanel::handleItemChanged);
    connect(m_opacitySlider, &QSlider::sliderMoved, this, &LayerPanel::handleSliderMoved);
    connect(m_opacitySlider, &QSlider::sliderReleased, this, &LayerPanel::handleSliderReleased);
    connect(m_opacitySlider, &QSlider::valueChanged, this, &LayerPanel::handleSliderValueChanged);
    connect(m_opacitySpin,
            qOverload<int>(&QSpinBox::valueChanged),
            this,
            &LayerPanel::handleSpinValueChanged);
    connect(m_blendMode,
            qOverload<int>(&QComboBox::currentIndexChanged),
            this,
            &LayerPanel::handleBlendModeChanged);

    setLayers({}, core::LayerId{});
}

void LayerPanel::setLayers(const std::vector<LayerRow>& rows, core::LayerId active)
{
    m_rows = rows;
    {
        const QSignalBlocker blocker(m_list);
        m_list->clear();
        // 上が一番上のレイヤー
        for (const LayerRow& row : std::views::reverse(m_rows)) {
            auto* item = new QListWidgetItem(QIcon(thumbnailFor(row)), row.name, m_list);
            item->setData(kLayerIdRole, static_cast<std::uint32_t>(row.id));
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            item->setCheckState(row.visible ? Qt::Checked : Qt::Unchecked);
            item->setToolTip(tr("Check to show the layer"));
            if (row.id == active) {
                m_list->setCurrentItem(item);
            }
        }
    }
    const auto found = std::ranges::find(m_rows, active, &LayerRow::id);
    const bool has_selection = found != m_rows.end();
    m_blendMode->setEnabled(has_selection);
    m_opacitySlider->setEnabled(has_selection);
    m_opacitySpin->setEnabled(has_selection);
    showSettings(has_selection ? &*found : nullptr);
}

void LayerPanel::setThumbnail(core::LayerId layer, const core::ImageRgba8& image)
{
    if (image.width == 0 || image.height == 0
        || image.pixels.size() < std::size_t{image.width} * image.height * 4) {
        return;
    }
    // 読み戻した値は sRGB で、不透明度を掛けていない（QImage の RGBA8888 と同じ）
    QImage copy(image.pixels.data(),
                static_cast<int>(image.width),
                static_cast<int>(image.height),
                static_cast<qsizetype>(image.width) * 4,
                QImage::Format_RGBA8888);
    m_thumbnails[layer] = copy.copy(); // image の画素を指さないよう複製する

    for (int i = 0; i < m_list->count(); ++i) {
        QListWidgetItem* item = m_list->item(i);
        if (layerOf(item) != layer) {
            continue;
        }
        const auto found = std::ranges::find(m_rows, layer, &LayerRow::id);
        if (found != m_rows.end()) {
            const QSignalBlocker blocker(m_list);
            item->setIcon(QIcon(thumbnailFor(*found)));
        }
    }
}

void LayerPanel::clearThumbnails()
{
    m_thumbnails.clear();
    setLayers(m_rows, selectedLayer());
}

void LayerPanel::setLayerActions(QAction* add_layer, QAction* delete_layer)
{
    m_addButton->setDefaultAction(add_layer);
    m_deleteButton->setDefaultAction(delete_layer);
}

core::LayerId LayerPanel::selectedLayer() const
{
    return layerOf(m_list->currentItem());
}

void LayerPanel::handleCurrentItemChanged(QListWidgetItem* current)
{
    const core::LayerId layer = layerOf(current);
    const auto found = std::ranges::find(m_rows, layer, &LayerRow::id);
    if (found == m_rows.end()) {
        return;
    }
    showSettings(&*found);
    emit layerSelected(layer);
}

void LayerPanel::handleItemChanged(QListWidgetItem* item)
{
    const core::LayerId layer = layerOf(item);
    const auto found = std::ranges::find(m_rows, layer, &LayerRow::id);
    if (found == m_rows.end()) {
        return;
    }
    const bool visible = item->checkState() == Qt::Checked;
    if (visible != found->visible) {
        found->visible = visible; // MainWindow が setLayers で出し直すまでの間も、同じ値を返す
        emit visibilityChanged(layer, visible);
    }
}

void LayerPanel::handleSliderMoved(int value)
{
    const QSignalBlocker blocker(m_opacitySpin);
    m_opacitySpin->setValue(value);
    if (const core::LayerId layer = selectedLayer(); layer != core::LayerId{}) {
        emit opacityPreviewed(layer, fromPercent(value));
    }
}

void LayerPanel::handleSliderReleased()
{
    if (const core::LayerId layer = selectedLayer(); layer != core::LayerId{}) {
        emit opacityChanged(layer, fromPercent(m_opacitySlider->value()));
    }
}

void LayerPanel::handleSliderValueChanged(int value)
{
    if (m_opacitySlider->isSliderDown()) {
        return; // ドラッグの間は sliderMoved、離したときに sliderReleased で扱う
    }
    // キーボードや溝のクリックで変えた（1 回ごとに確定する）
    const QSignalBlocker blocker(m_opacitySpin);
    m_opacitySpin->setValue(value);
    if (const core::LayerId layer = selectedLayer(); layer != core::LayerId{}) {
        emit opacityChanged(layer, fromPercent(value));
    }
}

void LayerPanel::handleSpinValueChanged(int value)
{
    {
        const QSignalBlocker blocker(m_opacitySlider);
        m_opacitySlider->setValue(value);
    }
    if (const core::LayerId layer = selectedLayer(); layer != core::LayerId{}) {
        emit opacityChanged(layer, fromPercent(value));
    }
}

void LayerPanel::handleBlendModeChanged(int index)
{
    if (index < 0 || std::cmp_greater_equal(index, core::kBlendModeCount)) {
        return;
    }
    if (const core::LayerId layer = selectedLayer(); layer != core::LayerId{}) {
        emit blendModeChanged(layer, static_cast<core::BlendMode>(index));
    }
}

void LayerPanel::showSettings(const LayerRow* row)
{
    const int percent = row != nullptr ? toPercent(row->opacity) : kPercentMax;
    const auto mode = row != nullptr ? row->blendMode : core::BlendMode::Normal;
    const QSignalBlocker slider_blocker(m_opacitySlider);
    const QSignalBlocker spin_blocker(m_opacitySpin);
    const QSignalBlocker blend_blocker(m_blendMode);
    m_opacitySlider->setValue(percent);
    m_opacitySpin->setValue(percent);
    m_blendMode->setCurrentIndex(static_cast<int>(mode));
}

QPixmap LayerPanel::thumbnailFor(const LayerRow& row) const
{
    QPixmap pixmap(kThumbnailDisplaySize, kThumbnailDisplaySize);
    QPainter painter(&pixmap);
    for (int top = 0; top < kThumbnailDisplaySize; top += kCheckerSize) {
        for (int left = 0; left < kThumbnailDisplaySize; left += kCheckerSize) {
            const bool light = ((left / kCheckerSize) + (top / kCheckerSize)) % 2 == 0;
            painter.fillRect(left,
                             top,
                             kCheckerSize,
                             kCheckerSize,
                             QColor::fromRgba(light ? kCheckerLight : kCheckerDark));
        }
    }
    const auto found = m_thumbnails.find(row.id);
    if (row.painted && found != m_thumbnails.end()) {
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(QRect(0, 0, kThumbnailDisplaySize, kThumbnailDisplaySize), found->second);
    }
    return pixmap;
}

} // namespace ppa3d::app
