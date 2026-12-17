#pragma once

// レイヤーパネル（#91、F-11、ADR-055）：一覧・サムネイル・選択・表示切替・不透明度・ブレンドモード（#92、F-39）・
//   名前の変更・並べ替え・ロック（#93、F-40、ADR-063）・塗る対象のテクスチャセットの切り替え（#94、F-18、ADR-065）・
//   テクスチャセットの高さから作る法線の強さ（#108、ADR-074）
//   一番上のコンボボックスでテクスチャセット（マテリアル）を選ぶと、一覧はそのテクスチャセットのレイヤーになる。
//   一覧は上が一番上のレイヤー（合成で上に重なる順）。各行はチェック（表示）・サムネイル・名前。
//   名前はダブルクリック（F2）で書き換え、行はドラッグで並べ替える。ロックした行はサムネイルに錠の印を出す。
//   ドキュメントは持たず、MainWindow が setLayers で表示する内容を渡し、操作はシグナルで返す。
//   不透明度のスライダーは、ドラッグの間は opacityPreviewed を出し、離したときに opacityChanged を 1 回出す
//   （ドラッグの間の変化で Undo の履歴が埋まらないように）。高さの強さのスライダーも同じ

#include "core/Document.h"
#include "core/Image.h"

#include <QImage>
#include <QPixmap>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <cstddef>
#include <map>
#include <vector>

class QAction;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QModelIndex;
class QListWidget;
class QListWidgetItem;
class QSlider;
class QSpinBox;
class QToolButton;

namespace ppa3d::app {

/// パネルに出すレイヤー 1 枚分
struct LayerRow
{
    core::LayerId id{};
    QString name;
    bool visible = true;
    /// 0〜1
    float opacity = 1.0F;
    core::BlendMode blendMode = core::BlendMode::Normal;
    /// ロック（塗れない）
    bool locked = false;
    /// 塗ったことがあるか（ベースカラーを確保済み）。無ければ空のサムネイルを出す
    bool painted = false;
};

class LayerPanel : public QWidget
{
    Q_OBJECT

public:
    explicit LayerPanel(QWidget* parent = nullptr);

    /// テクスチャセットの名前（Model::materials の順）を出し、current を選ぶ。シグナルは出さない。
    /// 1 つしか無ければ選べないようにする（出したままにして、テクスチャセットがあることは見せる）
    void setTextureSets(const QStringList& names, std::size_t current);
    /// 選んでいるテクスチャセットの番号
    [[nodiscard]] std::size_t selectedTextureSet() const;
    /// 選んでいるテクスチャセットの、高さから作る法線の強さを出す。シグナルは出さない
    void setHeightStrength(float strength);

    /// rows（先頭が一番下）を一覧に出し、active を選ぶ。シグナルは出さない
    void setLayers(const std::vector<LayerRow>& rows, core::LayerId active);
    /// layer のサムネイル（RGB は sRGB）を出す。setLayers をまたいで覚えておく
    void setThumbnail(core::LayerId layer, const core::ImageRgba8& image);
    /// 覚えているサムネイルをすべて捨てる（ドキュメントを替えたとき）
    void clearThumbnails();
    /// 下のボタンに、メニューと同じ操作（新しいレイヤー・レイヤーを削除）を割り当てる
    void setLayerActions(QAction* add_layer, QAction* delete_layer);

    /// 選んでいるレイヤー（無ければ 0）
    [[nodiscard]] core::LayerId selectedLayer() const;
    /// 選んでいるレイヤーの名前を書き換え始める（Layer > Rename Layer）
    void editSelectedName();

signals:
    /// 利用者がテクスチャセットを選んだ（塗る対象のテクスチャセットにする）
    void textureSetSelected(std::size_t texture_set);
    /// 利用者がレイヤーを選んだ（塗る対象にする）
    void layerSelected(core::LayerId layer);
    /// 利用者が表示を切り替えた
    void visibilityChanged(core::LayerId layer, bool visible);
    /// 不透明度のスライダーをドラッグしている（まだ確定していない。表示だけ変える）
    void opacityPreviewed(core::LayerId layer, float opacity);
    /// 不透明度を確定した（Undo の履歴に入れる）
    void opacityChanged(core::LayerId layer, float opacity);
    /// 利用者がブレンドモードを選んだ（Undo の履歴に入れる）
    void blendModeChanged(core::LayerId layer, core::BlendMode mode);
    /// 利用者が名前を書き換えた（前後の空白を除いた空でない名前。Undo の履歴に入れる）
    void layerRenamed(core::LayerId layer, const QString& name);
    /// 利用者が行をドラッグで動かした。position は動かした後の位置（先頭が一番下）
    void layerMoved(core::LayerId layer, std::size_t position);
    /// 利用者がロックを切り替えた
    void lockChanged(core::LayerId layer, bool locked);
    /// 高さの強さのスライダーをドラッグしている（まだ確定していない。表示だけ変える）
    void heightStrengthPreviewed(std::size_t texture_set, float strength);
    /// 高さの強さを確定した（Undo の履歴に入れる）
    void heightStrengthChanged(std::size_t texture_set, float strength);

private:
    void handleCurrentItemChanged(QListWidgetItem* current);
    void handleItemChanged(QListWidgetItem* item);
    void handleSliderMoved(int value);
    void handleSliderReleased();
    void handleSliderValueChanged(int value);
    void handleSpinValueChanged(int value);
    void handleBlendModeChanged(int index);
    void handleLockToggled(bool locked);
    void handleHeightSliderMoved(int value);
    void handleHeightSliderReleased();
    void handleHeightSliderValueChanged(int value);
    void handleHeightSpinValueChanged(double value);
    /// 一覧のモデルの行が動いた（ドラッグで並べ替えた）
    void handleRowsMoved(
        const QModelIndex& parent, int start, int end, const QModelIndex& destination, int row);
    /// 選んでいる行の不透明度とブレンドモードを、シグナルを出さずに出す（行が無ければ既定の値）
    void showSettings(const LayerRow* row);
    /// row のサムネイル（覚えていれば、それを市松模様の上に。無ければ市松模様だけ）
    [[nodiscard]] QPixmap thumbnailFor(const LayerRow& row) const;

    std::vector<LayerRow> m_rows;
    /// 読み戻したサムネイル（市松模様と重ねる前）
    std::map<core::LayerId, QImage> m_thumbnails;
    // 部品は親子関係で所有する
    QComboBox* m_textureSet = nullptr;
    QSlider* m_heightSlider = nullptr;
    QDoubleSpinBox* m_heightSpin = nullptr;
    QListWidget* m_list = nullptr;
    QComboBox* m_blendMode = nullptr;
    QCheckBox* m_lock = nullptr;
    QSlider* m_opacitySlider = nullptr;
    QSpinBox* m_opacitySpin = nullptr;
    QToolButton* m_addButton = nullptr;
    QToolButton* m_deleteButton = nullptr;
};

} // namespace ppa3d::app
