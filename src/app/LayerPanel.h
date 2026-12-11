#pragma once

// レイヤーパネル（#91、F-11、ADR-055）：一覧・サムネイル・選択・表示切替・不透明度
//   一覧は上が一番上のレイヤー（合成で上に重なる順）。各行はチェック（表示）・サムネイル・名前。
//   ドキュメントは持たず、MainWindow が setLayers で表示する内容を渡し、操作はシグナルで返す。
//   不透明度のスライダーは、ドラッグの間は opacityPreviewed を出し、離したときに opacityChanged を 1 回出す
//   （ドラッグの間の変化で Undo の履歴が埋まらないように）

#include "core/Document.h"
#include "core/Image.h"

#include <QImage>
#include <QPixmap>
#include <QString>
#include <QWidget>

#include <map>
#include <vector>

class QAction;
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
    /// 塗ったことがあるか（ベースカラーを確保済み）。無ければ空のサムネイルを出す
    bool painted = false;
};

class LayerPanel : public QWidget
{
    Q_OBJECT

public:
    explicit LayerPanel(QWidget* parent = nullptr);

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

signals:
    /// 利用者がレイヤーを選んだ（塗る対象にする）
    void layerSelected(core::LayerId layer);
    /// 利用者が表示を切り替えた
    void visibilityChanged(core::LayerId layer, bool visible);
    /// 不透明度のスライダーをドラッグしている（まだ確定していない。表示だけ変える）
    void opacityPreviewed(core::LayerId layer, float opacity);
    /// 不透明度を確定した（Undo の履歴に入れる）
    void opacityChanged(core::LayerId layer, float opacity);

private:
    void handleCurrentItemChanged(QListWidgetItem* current);
    void handleItemChanged(QListWidgetItem* item);
    void handleSliderMoved(int value);
    void handleSliderReleased();
    void handleSliderValueChanged(int value);
    void handleSpinValueChanged(int value);
    /// 選んでいる行の不透明度を、シグナルを出さずに出す
    void showOpacity(int percent);
    /// row のサムネイル（覚えていれば、それを市松模様の上に。無ければ市松模様だけ）
    [[nodiscard]] QPixmap thumbnailFor(const LayerRow& row) const;

    std::vector<LayerRow> m_rows;
    /// 読み戻したサムネイル（市松模様と重ねる前）
    std::map<core::LayerId, QImage> m_thumbnails;
    // 部品は親子関係で所有する
    QListWidget* m_list = nullptr;
    QSlider* m_opacitySlider = nullptr;
    QSpinBox* m_opacitySpin = nullptr;
    QToolButton* m_addButton = nullptr;
    QToolButton* m_deleteButton = nullptr;
};

} // namespace ppa3d::app
