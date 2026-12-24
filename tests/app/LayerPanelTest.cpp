// レイヤーパネル（#91、ADR-055。名前・並べ替え・ロックは #93、ADR-063）。画面は出さない（QT_QPA_PLATFORM=offscreen。tests/CMakeLists.txt）

#include "app/LayerPanel.h"
#include "app/BrushPanel.h"
#include "app/PanelScrollArea.h"
#include "core/Document.h"
#include "core/Image.h"

#include <gtest/gtest.h>

#include <QAbstractItemModel>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMainWindow>
#include <QModelIndex>
#include <QObject>
#include <QSlider>
#include <QSpinBox>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace {

using ppa3d::app::LayerPanel;
using ppa3d::app::LayerRow;
using ppa3d::core::LayerId;

constexpr LayerId kBottom{1};
constexpr LayerId kTop{2};
constexpr float kHalf = 0.5F;
constexpr std::uint8_t kFull = 255;

/// 下に不透明度 50% の「Bottom」、上に隠した「Top」
std::vector<LayerRow> twoRows()
{
    return {LayerRow{.id = kBottom,
                     .name = "Bottom",
                     .visible = true,
                     .opacity = kHalf,
                     .painted = true},
            LayerRow{.id = kTop, .name = "Top", .visible = false, .opacity = 1.0F, .painted = false}};
}

QListWidget& listOf(LayerPanel& panel)
{
    return *panel.findChild<QListWidget*>("layerList");
}

QSlider& sliderOf(LayerPanel& panel)
{
    return *panel.findChild<QSlider*>("layerOpacitySlider");
}

QComboBox& blendOf(LayerPanel& panel)
{
    return *panel.findChild<QComboBox*>("layerBlendMode");
}

QSpinBox& spinOf(LayerPanel& panel)
{
    return *panel.findChild<QSpinBox*>("layerOpacity");
}

QSlider& heightSliderOf(LayerPanel& panel)
{
    return *panel.findChild<QSlider*>("heightStrengthSlider");
}

QDoubleSpinBox& heightSpinOf(LayerPanel& panel)
{
    return *panel.findChild<QDoubleSpinBox*>("heightStrength");
}

/// 高さの強さのシグナル（テクスチャセットの番号と強さ）
struct HeightSignals
{
    std::vector<std::pair<std::size_t, float>> previewed;
    std::vector<std::pair<std::size_t, float>> changed;

    explicit HeightSignals(LayerPanel& panel)
    {
        QObject::connect(&panel,
                         &LayerPanel::heightStrengthPreviewed,
                         [this](std::size_t texture_set, float strength) {
                             previewed.emplace_back(texture_set, strength);
                         });
        QObject::connect(&panel,
                         &LayerPanel::heightStrengthChanged,
                         [this](std::size_t texture_set, float strength) {
                             changed.emplace_back(texture_set, strength);
                         });
    }
};

/// パネルのシグナルを順に記録する
struct Signals
{
    std::vector<LayerId> selected;
    std::vector<std::pair<LayerId, bool>> visibility;
    std::vector<std::pair<LayerId, float>> previewed;
    std::vector<std::pair<LayerId, float>> changed;
    std::vector<std::pair<LayerId, ppa3d::core::BlendMode>> modes;
    std::vector<std::pair<LayerId, QString>> renamed;
    std::vector<std::pair<LayerId, std::size_t>> moved;
    std::vector<std::pair<LayerId, bool>> locks;

    explicit Signals(LayerPanel& panel)
    {
        QObject::connect(&panel, &LayerPanel::layerSelected, [this](LayerId layer) {
            selected.push_back(layer);
        });
        QObject::connect(&panel, &LayerPanel::visibilityChanged, [this](LayerId layer, bool shown) {
            visibility.emplace_back(layer, shown);
        });
        QObject::connect(&panel,
                         &LayerPanel::opacityPreviewed,
                         [this](LayerId layer, float opacity) {
                             previewed.emplace_back(layer, opacity);
                         });
        QObject::connect(&panel, &LayerPanel::opacityChanged, [this](LayerId layer, float opacity) {
            changed.emplace_back(layer, opacity);
        });
        QObject::connect(&panel,
                         &LayerPanel::blendModeChanged,
                         [this](LayerId layer, ppa3d::core::BlendMode mode) {
                             modes.emplace_back(layer, mode);
                         });
        QObject::connect(&panel,
                         &LayerPanel::layerRenamed,
                         [this](LayerId layer, const QString& name) {
                             renamed.emplace_back(layer, name);
                         });
        QObject::connect(&panel,
                         &LayerPanel::layerMoved,
                         [this](LayerId layer, std::size_t position) {
                             moved.emplace_back(layer, position);
                         });
        QObject::connect(&panel, &LayerPanel::lockChanged, [this](LayerId layer, bool locked) {
            locks.emplace_back(layer, locked);
        });
    }

    [[nodiscard]] bool empty() const
    {
        return selected.empty() && visibility.empty() && previewed.empty() && changed.empty()
               && modes.empty() && renamed.empty() && moved.empty() && locks.empty();
    }
};

} // namespace

TEST(LayerPanelTest, ListsTheTopLayerFirstWithoutSignals)
{
    LayerPanel panel;
    const Signals events(panel);
    panel.setLayers(twoRows(), kBottom);

    QListWidget& list = listOf(panel);
    ASSERT_EQ(list.count(), 2);
    EXPECT_EQ(list.item(0)->text(), "Top");
    EXPECT_EQ(list.item(0)->checkState(), Qt::Unchecked);
    EXPECT_EQ(list.item(1)->text(), "Bottom");
    EXPECT_EQ(list.item(1)->checkState(), Qt::Checked);
    // 塗る対象を選び、その不透明度を出す
    EXPECT_EQ(panel.selectedLayer(), kBottom);
    EXPECT_EQ(spinOf(panel).value(), 50);
    EXPECT_EQ(sliderOf(panel).value(), 50);
    EXPECT_TRUE(events.empty());
}

TEST(LayerPanelTest, SelectingARowSelectsTheLayer)
{
    LayerPanel panel;
    panel.setLayers(twoRows(), kBottom);
    Signals events(panel);
    listOf(panel).setCurrentRow(0);
    EXPECT_EQ(events.selected, std::vector<LayerId>{kTop});
    EXPECT_EQ(spinOf(panel).value(), 100); // 選んだレイヤーの不透明度
}

TEST(LayerPanelTest, CheckingARowTogglesVisibility)
{
    LayerPanel panel;
    panel.setLayers(twoRows(), kBottom);
    Signals events(panel);
    listOf(panel).item(0)->setCheckState(Qt::Checked);
    ASSERT_EQ(events.visibility.size(), 1U);
    EXPECT_EQ(events.visibility.at(0), std::make_pair(kTop, true));
    // 名前やアイコンを変えただけでは出さない
    listOf(panel).item(0)->setText("Renamed");
    EXPECT_EQ(events.visibility.size(), 1U);
}

TEST(LayerPanelTest, EditingANameRenamesTheLayer)
{
    LayerPanel panel;
    panel.setLayers(twoRows(), kBottom);
    Signals events(panel);
    QListWidgetItem* top = listOf(panel).item(0);
    EXPECT_TRUE((top->flags() & Qt::ItemIsEditable) != 0);

    // 前後の空白は除く
    top->setText("  Skin  ");
    ASSERT_EQ(events.renamed.size(), 1U);
    EXPECT_EQ(events.renamed.at(0), std::make_pair(kTop, QString("Skin")));
    EXPECT_EQ(top->text(), "Skin");
    // 空の名前・同じ名前にはしない（元の名前に戻す）
    top->setText("   ");
    top->setText("Skin ");
    EXPECT_EQ(events.renamed.size(), 1U);
    EXPECT_EQ(top->text(), "Skin");
    EXPECT_TRUE(events.visibility.empty());
}

TEST(LayerPanelTest, UpdatingTheSameLayersKeepsTheRows)
{
    // 行を押して選んだ直後の出し直しで、押している項目を消さない（そのままドラッグできるように）
    LayerPanel panel;
    panel.setLayers(twoRows(), kBottom);
    const QListWidgetItem* top = listOf(panel).item(0);
    std::vector<LayerRow> rows = twoRows();
    rows.at(1).name = "Skin";
    rows.at(1).visible = true;
    panel.setLayers(rows, kTop);
    EXPECT_EQ(listOf(panel).item(0), top);
    EXPECT_EQ(top->text(), "Skin");
    EXPECT_EQ(top->checkState(), Qt::Checked);
    EXPECT_EQ(panel.selectedLayer(), kTop);

    // 並びが変われば作り直す
    std::swap(rows.at(0), rows.at(1));
    panel.setLayers(rows, kTop);
    EXPECT_EQ(listOf(panel).item(0)->text(), "Bottom");
    EXPECT_EQ(listOf(panel).item(1)->text(), "Skin");
    EXPECT_EQ(panel.selectedLayer(), kTop);
}

TEST(LayerPanelTest, DraggingARowMovesTheLayer)
{
    LayerPanel panel;
    panel.setLayers(twoRows(), kBottom);
    Signals events(panel);
    QAbstractItemModel* model = listOf(panel).model();

    // 一番上の行（Top）を一番下へ：ドキュメントの位置は 0（一番下）
    ASSERT_TRUE(model->moveRow(QModelIndex(), 0, QModelIndex(), 2));
    ASSERT_EQ(events.moved.size(), 1U);
    EXPECT_EQ(events.moved.at(0), std::make_pair(kTop, std::size_t{0}));
    // 一番下の行（Top）を一番上へ：位置は 1（一番上）
    ASSERT_TRUE(model->moveRow(QModelIndex(), 1, QModelIndex(), 0));
    ASSERT_EQ(events.moved.size(), 2U);
    EXPECT_EQ(events.moved.at(1), std::make_pair(kTop, std::size_t{1}));
}

TEST(LayerPanelTest, LockFollowsTheSelectionAndCommitsOnChange)
{
    LayerPanel panel;
    std::vector<LayerRow> rows = twoRows();
    rows.at(1).locked = true; // Top
    panel.setLayers(rows, kTop);
    Signals events(panel);
    auto& lock = *panel.findChild<QCheckBox*>("layerLock");
    EXPECT_TRUE(lock.isChecked());
    EXPECT_TRUE(listOf(panel).item(0)->toolTip().contains("locked"));

    listOf(panel).setCurrentRow(1); // Bottom
    EXPECT_FALSE(lock.isChecked());
    EXPECT_TRUE(events.locks.empty());
    lock.setChecked(true);
    ASSERT_EQ(events.locks.size(), 1U);
    EXPECT_EQ(events.locks.at(0), std::make_pair(kBottom, true));

    panel.setLayers({}, LayerId{});
    EXPECT_FALSE(lock.isEnabled());
}

TEST(LayerPanelTest, DraggingTheSliderCommitsOnce)
{
    LayerPanel panel;
    panel.setLayers(twoRows(), kBottom);
    Signals events(panel);
    QSlider& slider = sliderOf(panel);

    slider.setSliderDown(true);
    constexpr int kFirstPercent = 40;
    constexpr int kLastPercent = 30;
    slider.setSliderPosition(kFirstPercent);
    slider.setSliderPosition(kLastPercent);
    slider.setSliderDown(false); // 離す

    ASSERT_EQ(events.previewed.size(), 2U);
    EXPECT_EQ(events.previewed.at(0).first, kBottom);
    EXPECT_FLOAT_EQ(events.previewed.at(1).second, 0.3F);
    // 履歴に入れるのは離したときの 1 回だけ
    ASSERT_EQ(events.changed.size(), 1U);
    EXPECT_EQ(events.changed.at(0).first, kBottom);
    EXPECT_FLOAT_EQ(events.changed.at(0).second, 0.3F);
    EXPECT_EQ(spinOf(panel).value(), 30);
}

TEST(LayerPanelTest, KeyboardAndSpinBoxChangesCommitEachTime)
{
    LayerPanel panel;
    panel.setLayers(twoRows(), kBottom);
    Signals events(panel);
    constexpr int kSliderPercent = 60;
    constexpr int kSpinPercent = 25;
    sliderOf(panel).setValue(kSliderPercent); // キーボードや溝のクリック
    spinOf(panel).setValue(kSpinPercent);
    EXPECT_TRUE(events.previewed.empty());
    ASSERT_EQ(events.changed.size(), 2U);
    EXPECT_FLOAT_EQ(events.changed.at(0).second, 0.6F);
    EXPECT_FLOAT_EQ(events.changed.at(1).second, 0.25F);
    EXPECT_EQ(sliderOf(panel).value(), 25);
}

TEST(LayerPanelTest, NoSelectionDisablesOpacity)
{
    LayerPanel panel;
    panel.setLayers({}, LayerId{});
    EXPECT_EQ(listOf(panel).count(), 0);
    EXPECT_EQ(panel.selectedLayer(), LayerId{});
    EXPECT_FALSE(sliderOf(panel).isEnabled());
    EXPECT_FALSE(spinOf(panel).isEnabled());
}

TEST(LayerPanelTest, ThumbnailIsKeptAcrossUpdates)
{
    LayerPanel panel;
    panel.setLayers(twoRows(), kBottom);
    const QImage blank = listOf(panel).item(1)->icon().pixmap(48).toImage();

    // 赤一色のサムネイルを出すと、アイコンが変わる。出し直しても覚えている
    constexpr std::uint32_t kSize = 4;
    ppa3d::core::ImageRgba8 red{.width = kSize, .height = kSize, .pixels = {}};
    for (std::size_t i = 0; i < std::size_t{kSize} * kSize; ++i) {
        red.pixels.insert(red.pixels.end(), {kFull, 0, 0, kFull});
    }
    panel.setThumbnail(kBottom, red);
    const QImage painted = listOf(panel).item(1)->icon().pixmap(48).toImage();
    EXPECT_NE(painted, blank);
    panel.setLayers(twoRows(), kTop);
    EXPECT_EQ(listOf(panel).item(1)->icon().pixmap(48).toImage(), painted);

    // 捨てると空に戻る
    panel.clearThumbnails();
    EXPECT_EQ(listOf(panel).item(1)->icon().pixmap(48).toImage(), blank);
}

TEST(LayerPanelTest, BlendModeFollowsTheSelectionAndCommitsOnChange)
{
    // #92、ADR-056。並びは core::BlendMode の順
    using ppa3d::core::BlendMode;
    std::vector<LayerRow> rows = twoRows();
    rows.at(1).blendMode = BlendMode::Screen;
    LayerPanel panel;
    Signals events(panel);
    panel.setLayers(rows, kBottom);
    QComboBox& blend = blendOf(panel);
    ASSERT_EQ(blend.count(), static_cast<int>(ppa3d::core::kBlendModeCount));
    EXPECT_EQ(blend.currentIndex(), static_cast<int>(BlendMode::Normal));
    EXPECT_TRUE(blend.isEnabled());

    // 選ぶと、そのレイヤーのモードを出す（シグナルは選択だけ）
    listOf(panel).setCurrentRow(0);
    EXPECT_EQ(blend.currentIndex(), static_cast<int>(BlendMode::Screen));
    EXPECT_TRUE(events.modes.empty());

    blend.setCurrentIndex(static_cast<int>(BlendMode::Overlay));
    ASSERT_EQ(events.modes.size(), 1U);
    EXPECT_EQ(events.modes.at(0), std::make_pair(kTop, BlendMode::Overlay));

    panel.setLayers({}, LayerId{});
    EXPECT_FALSE(blend.isEnabled());
    EXPECT_EQ(events.modes.size(), 1U);
}

TEST(LayerPanelTest, LayersGetTheSpareHeightBelowTheBrushPanel)
{
    // #201：MainWindow と同じく、右のドックに Brush パネルと Layers パネルを縦に並べる。
    // 既定のウィンドウの大きさ（1280 × 800）で、Brush パネルは中身の高さまでで、レイヤーが 3 行以上切れずに見える
    constexpr int kWidth = 1280;
    constexpr int kHeight = 800;
    constexpr int kVisibleRows = 3;
    constexpr int kLayerCount = 5;
    QMainWindow window;
    window.setCentralWidget(new QWidget(&window));
    auto* brush = new ppa3d::app::BrushPanel(&window);
    auto* brush_dock = new QDockWidget("Brush", &window);
    brush_dock->setWidget(new ppa3d::app::PanelScrollArea(brush, brush_dock));
    window.addDockWidget(Qt::RightDockWidgetArea, brush_dock);
    auto* layers = new LayerPanel(&window);
    auto* layer_dock = new QDockWidget("Layers", &window);
    layer_dock->setWidget(layers);
    window.addDockWidget(Qt::RightDockWidgetArea, layer_dock);

    std::vector<LayerRow> rows;
    for (int i = 1; i <= kLayerCount; ++i) {
        rows.push_back(LayerRow{.id = LayerId{static_cast<std::uint32_t>(i)},
                                .name = QString("Layer %1").arg(i),
                                .painted = false});
    }
    layers->setLayers(rows, LayerId{1});
    const QListWidget& list = listOf(*layers);
    const int row_height = list.sizeHintForRow(0);
    ASSERT_GT(row_height, 0);
    window.show();
    // 低いウィンドウでは、Brush パネルをスクロールして一覧の高さを残す（ADR-075）
    constexpr int kLowHeight = 640;
    for (const int height : {kHeight, kLowHeight}) {
        window.resize(kWidth, height);
        QApplication::processEvents();
        EXPECT_EQ(window.height(), height);
        EXPECT_LE(brush_dock->widget()->height(), brush->sizeHint().height());
        EXPECT_GE(list.viewport()->height(), row_height * kVisibleRows)
            << "window " << height << " px, list " << list.viewport()->height() << " px, row "
            << row_height << " px";
    }
}

namespace {

QComboBox& textureSetOf(LayerPanel& panel)
{
    auto* combo = panel.findChild<QComboBox*>("layerTextureSet");
    EXPECT_NE(combo, nullptr);
    return *combo;
}

} // namespace

TEST(LayerPanelTest, TextureSetComboIsDisabledWithOneOrNoMaterial)
{
    // 1 つだけなら出したまま選べない（#94、ADR-065）
    LayerPanel panel;
    QComboBox& combo = textureSetOf(panel);
    panel.setTextureSets({"Body"}, 0);
    EXPECT_EQ(combo.count(), 1);
    EXPECT_FALSE(combo.isEnabled());
    panel.setTextureSets({}, 0);
    EXPECT_EQ(combo.count(), 0);
    EXPECT_FALSE(combo.isEnabled());
    EXPECT_EQ(panel.selectedTextureSet(), 0U);
}

TEST(LayerPanelTest, TextureSetComboListsTheMaterialsAndReportsTheChoice)
{
    // 塗る対象のテクスチャセット（#94、ADR-065）。選んだときだけシグナルを出す
    LayerPanel panel;
    QComboBox* combo = &textureSetOf(panel);
    std::vector<std::size_t> chosen;
    QObject::connect(&panel, &LayerPanel::textureSetSelected, [&chosen](std::size_t texture_set) {
        chosen.push_back(texture_set);
    });

    panel.setTextureSets({"Body", "Head", "Material 3"}, 2);
    EXPECT_EQ(combo->count(), 3);
    EXPECT_TRUE(combo->isEnabled());
    EXPECT_EQ(combo->currentText(), "Material 3");
    EXPECT_EQ(panel.selectedTextureSet(), 2U);
    EXPECT_TRUE(chosen.empty());

    // 利用者が選ぶ（activated は利用者の操作でだけ出る）
    combo->setCurrentIndex(1);
    emit combo->activated(1);
    EXPECT_EQ(chosen, std::vector<std::size_t>{1});
}

TEST(LayerPanelTest, TextureSetComboFollowsTheDocumentWithoutSignals)
{
    // 同じ名前で選び直しても、シグナルは出さずに選択だけ変える
    LayerPanel panel;
    QComboBox& combo = textureSetOf(panel);
    std::size_t signals_count = 0;
    QObject::connect(&panel, &LayerPanel::textureSetSelected, [&signals_count](std::size_t) {
        ++signals_count;
    });
    panel.setTextureSets({"Body", "Head"}, 1);
    panel.setTextureSets({"Body", "Head"}, 0);
    EXPECT_EQ(combo.currentIndex(), 0);
    EXPECT_EQ(combo.count(), 2);
    EXPECT_EQ(signals_count, 0U);
}

TEST(LayerPanelTest, HeightStrengthFollowsTheDocumentWithoutSignals)
{
    // 高さから作る法線の強さ（#108、ADR-074）。選んでいるテクスチャセットの値を出す
    LayerPanel panel;
    HeightSignals events(panel);
    EXPECT_DOUBLE_EQ(heightSpinOf(panel).value(), ppa3d::core::kDefaultHeightStrength);
    EXPECT_DOUBLE_EQ(heightSpinOf(panel).maximum(), ppa3d::core::kMaxHeightStrength);
    constexpr float kStrength = 2.5F;
    panel.setHeightStrength(kStrength);
    EXPECT_DOUBLE_EQ(heightSpinOf(panel).value(), kStrength);
    EXPECT_EQ(heightSliderOf(panel).value(), 25); // 0.1 刻み
    EXPECT_TRUE(events.previewed.empty());
    EXPECT_TRUE(events.changed.empty());
}

TEST(LayerPanelTest, DraggingTheHeightStrengthCommitsOnce)
{
    LayerPanel panel;
    panel.setTextureSets({"Body", "Head"}, 1);
    HeightSignals events(panel);
    QSlider& slider = heightSliderOf(panel);

    slider.setSliderDown(true);
    constexpr int kFirst = 30;
    constexpr int kLast = 45;
    slider.setSliderPosition(kFirst);
    slider.setSliderPosition(kLast);
    slider.setSliderDown(false); // 離す

    ASSERT_EQ(events.previewed.size(), 2U);
    EXPECT_EQ(events.previewed.at(0).first, 1U); // 選んでいるテクスチャセット
    EXPECT_FLOAT_EQ(events.previewed.at(1).second, 4.5F);
    // 履歴に入れるのは離したときの 1 回だけ
    ASSERT_EQ(events.changed.size(), 1U);
    EXPECT_EQ(events.changed.at(0).first, 1U);
    EXPECT_FLOAT_EQ(events.changed.at(0).second, 4.5F);
    EXPECT_DOUBLE_EQ(heightSpinOf(panel).value(), 4.5);
}

TEST(LayerPanelTest, HeightStrengthSpinBoxCommitsEachTime)
{
    LayerPanel panel;
    panel.setTextureSets({"Body"}, 0);
    HeightSignals events(panel);
    constexpr int kSliderValue = 20;
    constexpr double kSpinValue = 7.5;
    heightSliderOf(panel).setValue(kSliderValue); // キーボードや溝のクリック
    heightSpinOf(panel).setValue(kSpinValue);
    EXPECT_TRUE(events.previewed.empty());
    ASSERT_EQ(events.changed.size(), 2U);
    EXPECT_FLOAT_EQ(events.changed.at(0).second, 2.0F);
    EXPECT_FLOAT_EQ(events.changed.at(1).second, 7.5F);
    EXPECT_EQ(heightSliderOf(panel).value(), 75);
}
