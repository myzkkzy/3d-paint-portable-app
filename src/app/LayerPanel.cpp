#include "app/LayerPanel.h"

#include "core/Document.h"
#include "core/Image.h"

#include <QAbstractItemView>
#include <QAction>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QModelIndex>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QRect>
#include <QRectF>
#include <QRgb>
#include <QSignalBlocker>
#include <QSize>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QStringList>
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
/// 一覧にいつも見せる行の数（#201、ADR-075）
constexpr int kMinimumVisibleRows = 3;
/// 透明な所に描く市松模様の 1 マス
constexpr int kCheckerSize = 6;
constexpr QRgb kCheckerLight = 0xFFFFFFFF;
constexpr QRgb kCheckerDark = 0xFFCCCCCC;
constexpr int kPercentMax = 100;
constexpr float kPercentScale = 100.0F;
/// 一覧の行に覚えておくレイヤーの ID
constexpr int kLayerIdRole = Qt::UserRole;
/// ロックの印（サムネイルの右下）の大きさ・余白・角の丸み・背景
constexpr int kLockBadgeSize = 18;
constexpr int kLockBadgeMargin = 2;
constexpr qreal kLockBadgeRadius = 4.0;
constexpr QRgb kLockBadgeBackground = 0xAA000000;
/// 錠の絵は 6 × 6 のマス目で描く：掛け金（上半分の弧）・本体・線の太さ
constexpr qreal kLockGrid = 6.0;
constexpr QRectF kLockShackle{2.0, 1.0, 2.0, 2.6};
constexpr QRectF kLockBody{1.5, 2.6, 3.0, 2.4};
constexpr qreal kLockLineWidth = 0.8;
/// QPainter::drawArc の角度（1/16 度）で半円
constexpr int kHalfCircle = 180 * 16;

/// 高さの強さのスライダーは 0.1 刻み（値 × kHeightSliderScale）
constexpr float kHeightSliderScale = 10.0F;
constexpr int kHeightDecimals = 1;
constexpr double kHeightSpinStep = 0.1;

int toHeightSlider(float strength)
{
    return static_cast<int>(std::lround(strength * kHeightSliderScale));
}

float fromHeightSlider(int value)
{
    return static_cast<float>(value) / kHeightSliderScale;
}

int toPercent(float opacity)
{
    return static_cast<int>(std::lround(opacity * kPercentScale));
}

float fromPercent(int percent)
{
    return static_cast<float>(percent) / kPercentScale;
}

/// サムネイルの右下に錠の印を描く（ロックしたレイヤー）
void drawLockBadge(QPainter& painter)
{
    const qreal left = kThumbnailDisplaySize - kLockBadgeSize - kLockBadgeMargin;
    const qreal top = kThumbnailDisplaySize - kLockBadgeSize - kLockBadgeMargin;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor::fromRgba(kLockBadgeBackground));
    painter.drawRoundedRect(QRectF(left, top, kLockBadgeSize, kLockBadgeSize),
                            kLockBadgeRadius,
                            kLockBadgeRadius);
    // マス目の座標で、掛け金（上の半円）と本体（四角）を描く
    painter.translate(left, top);
    painter.scale(kLockBadgeSize / kLockGrid, kLockBadgeSize / kLockGrid);
    QPen pen(Qt::white);
    pen.setWidthF(kLockLineWidth);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    painter.drawArc(kLockShackle, 0, kHalfCircle);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::white);
    painter.drawRect(kLockBody);
    painter.restore();
}

core::LayerId layerOf(const QListWidgetItem* item)
{
    return item != nullptr ? core::LayerId{item->data(kLayerIdRole).toUInt()} : core::LayerId{};
}

} // namespace

LayerPanel::LayerPanel(QWidget* parent)
    : QWidget(parent)
    , m_textureSet(new QComboBox(this))
    , m_heightSlider(new QSlider(Qt::Horizontal, this))
    , m_heightSpin(new QDoubleSpinBox(this))
    , m_list(new QListWidget(this))
    , m_blendMode(new QComboBox(this))
    , m_lock(new QCheckBox(tr("Lock"), this))
    , m_opacitySlider(new QSlider(Qt::Horizontal, this))
    , m_opacitySpin(new QSpinBox(this))
    , m_addButton(new QToolButton(this))
    , m_deleteButton(new QToolButton(this))
{
    auto* layout = new QVBoxLayout(this);
    // 余った高さは一覧に回す（右のドックで Brush パネルと並ぶとき。#201）
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);

    // 塗る対象のテクスチャセット（#94）。一覧はここで選んだテクスチャセットのレイヤー
    auto* texture_set_row = new QHBoxLayout;
    auto* texture_set_label = new QLabel(tr("Texture Set"), this);
    m_textureSet->setObjectName("layerTextureSet");
    m_textureSet->setToolTip(tr("Only the faces of the selected material are painted"));
    texture_set_label->setBuddy(m_textureSet);
    texture_set_row->addWidget(texture_set_label);
    texture_set_row->addWidget(m_textureSet, 1);
    layout->addLayout(texture_set_row);

    // 高さから作る法線の強さ（#108）。選んでいるテクスチャセットの値
    auto* height_row = new QHBoxLayout;
    auto* height_label = new QLabel(tr("Height Strength"), this);
    const QString height_tip = tr(
        "How strongly the painted height bumps the surface of this texture set");
    m_heightSlider->setObjectName("heightStrengthSlider");
    m_heightSlider->setRange(0, toHeightSlider(core::kMaxHeightStrength));
    m_heightSlider->setToolTip(height_tip);
    m_heightSpin->setObjectName("heightStrength");
    m_heightSpin->setRange(0.0, core::kMaxHeightStrength);
    m_heightSpin->setDecimals(kHeightDecimals);
    m_heightSpin->setSingleStep(kHeightSpinStep);
    m_heightSpin->setToolTip(height_tip);
    // 打っている途中の値で履歴に入れないよう、確定したときだけ値を変える
    m_heightSpin->setKeyboardTracking(false);
    height_label->setBuddy(m_heightSpin);
    height_row->addWidget(height_label);
    height_row->addWidget(m_heightSlider, 1);
    height_row->addWidget(m_heightSpin);
    layout->addLayout(height_row);

    m_list->setObjectName("layerList");
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setIconSize(QSize(kThumbnailDisplaySize, kThumbnailDisplaySize));
    // 名前はダブルクリック・F2 で書き換え、行はドラッグで並べ替える（#93）
    m_list->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    m_list->setDragDropMode(QAbstractItemView::InternalMove);
    m_list->setDefaultDropAction(Qt::MoveAction);
    layout->addWidget(m_list, 1);

    // 並びは core::BlendMode の順（項目の番号がそのまま値）。ロックも同じ行に置く
    // （既定のウィンドウの大きさでも、一覧にレイヤーが 3 行以上見えるように。#201）
    auto* blend_row = new QHBoxLayout;
    auto* blend_label = new QLabel(tr("Blend"), this);
    m_blendMode->setObjectName("layerBlendMode");
    m_blendMode->addItems({tr("Normal"), tr("Multiply"), tr("Screen"), tr("Overlay"), tr("Add")});
    blend_label->setBuddy(m_blendMode);
    blend_row->addWidget(blend_label);
    blend_row->addWidget(m_blendMode, 1);
    m_lock->setObjectName("layerLock");
    m_lock->setToolTip(tr("Locked layers cannot be painted"));
    blend_row->addWidget(m_lock);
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

    connect(m_textureSet, qOverload<int>(&QComboBox::activated), this, [this](int index) {
        if (index >= 0) {
            emit textureSetSelected(static_cast<std::size_t>(index));
        }
    });
    connect(m_heightSlider, &QSlider::sliderMoved, this, &LayerPanel::handleHeightSliderMoved);
    connect(m_heightSlider, &QSlider::sliderReleased, this, &LayerPanel::handleHeightSliderReleased);
    connect(m_heightSlider,
            &QSlider::valueChanged,
            this,
            &LayerPanel::handleHeightSliderValueChanged);
    connect(m_heightSpin,
            qOverload<double>(&QDoubleSpinBox::valueChanged),
            this,
            &LayerPanel::handleHeightSpinValueChanged);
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
    connect(m_lock, &QCheckBox::toggled, this, &LayerPanel::handleLockToggled);
    connect(m_list->model(), &QAbstractItemModel::rowsMoved, this, &LayerPanel::handleRowsMoved);

    setTextureSets({}, 0);
    setHeightStrength(core::kDefaultHeightStrength);
    setLayers({}, core::LayerId{});
}

void LayerPanel::setTextureSets(const QStringList& names, std::size_t current)
{
    const QSignalBlocker blocker(m_textureSet);
    // 名前が同じなら項目は作り直さない（開いている一覧を閉じないように）
    QStringList shown;
    for (int i = 0; i < m_textureSet->count(); ++i) {
        shown << m_textureSet->itemText(i);
    }
    if (shown != names) {
        m_textureSet->clear();
        m_textureSet->addItems(names);
    }
    const auto count = static_cast<std::size_t>(names.size());
    m_textureSet->setCurrentIndex(current < count ? static_cast<int>(current) : -1);
    m_textureSet->setEnabled(names.size() > 1);
}

std::size_t LayerPanel::selectedTextureSet() const
{
    const int index = m_textureSet->currentIndex();
    return index >= 0 ? static_cast<std::size_t>(index) : 0;
}

void LayerPanel::setHeightStrength(float strength)
{
    const QSignalBlocker slider_blocker(m_heightSlider);
    const QSignalBlocker spin_blocker(m_heightSpin);
    m_heightSlider->setValue(toHeightSlider(strength));
    m_heightSpin->setValue(strength);
}

void LayerPanel::setLayers(const std::vector<LayerRow>& rows, core::LayerId active)
{
    m_rows = rows;
    {
        const QSignalBlocker blocker(m_list);
        // 並びが同じなら項目を作り直さない。行を押して選んだ直後に作り直すと、
        // 押している項目が消えて、そのままのドラッグ（並べ替え）が止まるため（#93）
        bool same_order = std::cmp_equal(m_list->count(), m_rows.size());
        for (int i = 0; same_order && i < m_list->count(); ++i) {
            same_order = layerOf(m_list->item(i)) == m_rows.at(m_rows.size() - 1 - i).id;
        }
        if (!same_order) {
            m_list->clear();
            // 上が一番上のレイヤー
            for (const LayerRow& row : std::views::reverse(m_rows)) {
                auto* item = new QListWidgetItem(m_list);
                item->setData(kLayerIdRole, static_cast<std::uint32_t>(row.id));
                item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable
                               | Qt::ItemIsEditable | Qt::ItemIsDragEnabled);
            }
        }
        for (int i = 0; i < m_list->count(); ++i) {
            QListWidgetItem* item = m_list->item(i);
            const LayerRow& row = m_rows.at(m_rows.size() - 1 - i);
            item->setIcon(QIcon(thumbnailFor(row)));
            item->setText(row.name);
            item->setCheckState(row.visible ? Qt::Checked : Qt::Unchecked);
            item->setToolTip(row.locked ? tr("Check to show the layer. The layer is locked.")
                                        : tr("Check to show the layer"));
            if (row.id == active) {
                m_list->setCurrentItem(item);
            }
        }
        if (std::ranges::find(m_rows, active, &LayerRow::id) == m_rows.end()) {
            m_list->setCurrentItem(nullptr);
        }
    }
    // 行の高さは文字の大きさや見た目の設定で変わるので、項目ができてから決める
    if (m_list->count() > 0) {
        m_list->setMinimumHeight((m_list->sizeHintForRow(0) * kMinimumVisibleRows)
                                 + (m_list->frameWidth() * 2));
    }
    const auto found = std::ranges::find(m_rows, active, &LayerRow::id);
    const bool has_selection = found != m_rows.end();
    m_blendMode->setEnabled(has_selection);
    m_opacitySlider->setEnabled(has_selection);
    m_opacitySpin->setEnabled(has_selection);
    m_lock->setEnabled(has_selection);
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

void LayerPanel::editSelectedName()
{
    if (QListWidgetItem* item = m_list->currentItem()) {
        m_list->setFocus();
        m_list->editItem(item);
    }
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
    const QString name = item->text().trimmed();
    if (item->text() != found->name) {
        if (name.isEmpty() || name == found->name) {
            // 空の名前にはしない。前後の空白だけの違いも元に戻す
            const QSignalBlocker blocker(m_list);
            item->setText(found->name);
            return;
        }
        found->name = name;
        {
            const QSignalBlocker blocker(m_list);
            item->setText(name);
        }
        emit layerRenamed(layer, name);
    }
}

void LayerPanel::handleRowsMoved(const QModelIndex& /*parent*/,
                                 int start,
                                 int /*end*/,
                                 const QModelIndex& /*destination*/,
                                 int row)
{
    // 動かした行の、動かした後の一覧の位置（上から）。下へ動かすと、row は動かす前の行も数えている
    const int list_index = row > start ? row - 1 : row;
    const QListWidgetItem* item = m_list->item(list_index);
    const core::LayerId layer = layerOf(item);
    if (layer == core::LayerId{} || m_list->count() == 0) {
        return;
    }
    // 一覧は上が一番上なので、ドキュメントの位置（先頭が一番下）に直す
    const auto position = static_cast<std::size_t>(m_list->count() - 1 - list_index);
    emit layerMoved(layer, position);
}

void LayerPanel::handleLockToggled(bool locked)
{
    if (const core::LayerId layer = selectedLayer(); layer != core::LayerId{}) {
        emit lockChanged(layer, locked);
    }
}

void LayerPanel::handleHeightSliderMoved(int value)
{
    const QSignalBlocker blocker(m_heightSpin);
    m_heightSpin->setValue(fromHeightSlider(value));
    emit heightStrengthPreviewed(selectedTextureSet(), fromHeightSlider(value));
}

void LayerPanel::handleHeightSliderReleased()
{
    emit heightStrengthChanged(selectedTextureSet(), fromHeightSlider(m_heightSlider->value()));
}

void LayerPanel::handleHeightSliderValueChanged(int value)
{
    // ドラッグの間は sliderMoved で表示だけ変え、離したときに確定する。キー・クリックで変えたときはすぐ確定する
    if (m_heightSlider->isSliderDown()) {
        return;
    }
    const QSignalBlocker blocker(m_heightSpin);
    m_heightSpin->setValue(fromHeightSlider(value));
    emit heightStrengthChanged(selectedTextureSet(), fromHeightSlider(value));
}

void LayerPanel::handleHeightSpinValueChanged(double value)
{
    {
        const QSignalBlocker blocker(m_heightSlider);
        m_heightSlider->setValue(toHeightSlider(static_cast<float>(value)));
    }
    emit heightStrengthChanged(selectedTextureSet(), static_cast<float>(value));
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
    const QSignalBlocker lock_blocker(m_lock);
    m_opacitySlider->setValue(percent);
    m_opacitySpin->setValue(percent);
    m_blendMode->setCurrentIndex(static_cast<int>(mode));
    m_lock->setChecked(row != nullptr && row->locked);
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
    if (row.locked) {
        drawLockBadge(painter);
    }
    return pixmap;
}

} // namespace ppa3d::app
