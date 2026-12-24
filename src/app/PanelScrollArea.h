#pragma once

// ドックに置くパネルを、低いウィンドウでは縦にスクロールできるようにする入れ物（#109、ADR-075）
//   高さは中身の高さまで広がり、足りなければ縮んでスクロールバーを出す。幅は中身に合わせる（横にはスクロールしない）。
//   スクロールのホイールで、通り道にあるスライダーや数値の欄の値を変えてしまわないようにする

#include <QScrollArea>
#include <QSize>

class QEvent;
class QObject;
class QWidget;

namespace ppa3d::app {

class PanelScrollArea : public QScrollArea
{
    Q_OBJECT

public:
    /// panel の持ち主になる。panel の中の部品は作り終えておく
    explicit PanelScrollArea(QWidget* panel, QWidget* parent = nullptr);

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

protected:
    /// フォーカスの無い入力の部品へのホイールは、部品に渡さずスクロールに回す
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /// 縦のスクロールバーの分を足した幅
    [[nodiscard]] int widthFor(int panel_width) const;
};

} // namespace ppa3d::app
