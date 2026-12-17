#pragma once

// Vulkan の描画先になるネイティブウィンドウ（#23、#24、#25。architecture.md 3 章）
//   Qt の描画（QPainter）は使わず、ウィンドウのハンドル（HWND）を rhi に渡して surface を作る。
//   Vulkan のヘッダは使わない（surface の実体は app から渡された生成関数が作る）。
//   描くのは必要なときだけ（Qt の paintEvent：表示・露出・リサイズ・update()）。
//   カメラの操作（#33、ADR-027）：マウスの入力をここで core::OrbitCamera の操作に直し、
//   カメラを rhi::FrameDesc に載せて描く。
//   ブラシカーソル（#80、ADR-042）：マウスの位置からレイを飛ばし、モデル（core::MeshBvh）に当たるときだけ、
//   画面上の円（ブラシの半径）を rhi::FrameDesc に載せる。描くたびに今のカメラで求め直す。
//   ペイント（#82、ADR-044）：左ボタンのドラッグでストロークを描く。マウスの動きを一定間隔のスタンプに補間し（#83、ADR-045）、
//   次に描くフレームの rhi::FrameDesc に載せる（塗るのは render）。ストロークの間はカメラを動かさない

#include "core/Bounds.h"
#include "core/Brush.h"
#include "core/Channel.h"
#include "core/MeshBvh.h"
#include "core/OrbitCamera.h"
#include "core/StrokeInterpolator.h"
#include "core/StrokeSample.h"
#include "core/StrokeTiming.h"
#include "rhi/Surface.h"

#include <QPointF>
#include <QTimer>
#include <QWidget>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

class QMouseEvent;
class QPaintEngine;
class QWheelEvent;

namespace ppa3d::viewport {

/// ウィンドウのハンドルから surface を作る関数。失敗したら例外を投げる
using SurfaceFactory = std::function<std::unique_ptr<rhi::Surface>(const rhi::SurfaceDesc&)>;

class ViewportWidget : public QWidget
{
    Q_OBJECT

public:
    explicit ViewportWidget(SurfaceFactory surface_factory, QWidget* parent = nullptr);
    ~ViewportWidget() override;

    ViewportWidget(const ViewportWidget&) = delete;
    ViewportWidget& operator=(const ViewportWidget&) = delete;
    ViewportWidget(ViewportWidget&&) = delete;
    ViewportWidget& operator=(ViewportWidget&&) = delete;

    /// Qt には描かせない（描画はすべて Vulkan で行う）
    [[nodiscard]] QPaintEngine* paintEngine() const override { return nullptr; }

    /// surface を作れているか
    [[nodiscard]] bool hasSurface() const noexcept { return m_surface != nullptr; }

    /// 表示するモデルの範囲（フレーミングに使う）。次に描くときに、全体が収まるようにカメラを動かす
    void setSceneBounds(const core::Bounds& bounds);

    /// モデルの全体が収まるようにカメラを動かす（範囲が無ければ何もしない）
    void frameScene();

    [[nodiscard]] const core::OrbitCamera& camera() const noexcept { return m_camera; }

    /// マウスの下の面を求める BVH（表示しているモデルから作ったもの）。ブラシカーソルを出すかを決めるのに使う
    void setPickingBvh(core::MeshBvh bvh);

    /// ブラシの設定（半径は論理ピクセル）。範囲に収めて使う。塗っている最中なら、次のストロークから使う
    void setBrush(const core::Brush& brush);
    [[nodiscard]] const core::Brush& brush() const noexcept { return m_brush; }

    /// 左ボタンのドラッグで塗るか（塗れるドキュメントがあるときだけ true にする）。
    /// false にしたとき塗っている最中なら、そのストロークを終える
    void setPaintEnabled(bool enabled);
    [[nodiscard]] bool isPaintEnabled() const noexcept { return m_paintEnabled; }

    /// 1 チャンネルだけを表示するなら、そのチャンネル。空ならマテリアルの表示（#105、ADR-071）
    void setDisplayChannel(std::optional<core::Channel> channel);
    [[nodiscard]] std::optional<core::Channel> displayChannel() const noexcept
    {
        return m_displayChannel;
    }

    /// 環境光（HDRI）を縦の軸のまわりに回した角度（ラジアン。Shift＋右ドラッグで変わる。#107、ADR-073）
    [[nodiscard]] float environmentRotation() const noexcept { return m_environmentRotation; }
    /// 環境光の回転を 0 に戻す（「表示 > ライトの回転をリセット」）
    void resetEnvironmentRotation();

    /// 塗っている最中ならストロークを終え、まだ描いていないストロークをすぐに描く
    /// （書き出しの前に、塗った分をすべてテクスチャに入れる。#86）
    void flushStroke();

    /// ストロークごとに、入力から描き終わるまでの遅延とフレームの時間を測り、終わりにログに出すか（#87、ADR-049）。
    /// GPU の時間は、計測を有効にして作った surface でだけ測れる
    void setStrokeTimingEnabled(bool enabled);

    /// マウスのドラッグで何をするか
    enum class DragMode : std::uint8_t {
        None,
        Orbit,       ///< 中ボタン、Alt＋左ボタン
        Pan,         ///< Shift＋中ボタン、右ボタン
        RotateLight, ///< Shift＋右ボタン（環境光を回す。#107）
        Paint,       ///< 左ボタン（塗れるとき）
    };

signals:
    /// ストロークを始める直前（塗るレイヤーのチャンネルを確保するのに使う。この後のフレームで塗り始める）
    void strokeStarted();
    /// ストロークを終えた（終わりを載せたフレームを描いた後とは限らない）
    void strokeFinished();
    /// ストロークの終わりを載せたフレームを記録した（render が塗った分をレイヤーに書き込んだ。
    /// 描けずに捨てたときも送る）。この後で、塗った分を Undo の履歴に入れる（#89、ADR-053）
    void strokeCommitted();

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void createSurface();
    void destroySurface();
    void renderFrame();
    /// 画面の縦横比（幅 ÷ 高さ。大きさが無ければ 1）
    [[nodiscard]] float aspectRatio() const;
    /// 今のマウスの位置とカメラで描くブラシカーソル（物理ピクセル）。
    /// マウスが外にある・カメラを動かしている・モデルに当たらなければ空
    [[nodiscard]] std::optional<core::BrushCursor> brushCursor() const;
    /// position（論理ピクセル）のマウスの入力（物理ピクセル。筆圧は 1）
    [[nodiscard]] core::StrokeSample strokeSample(QPointF position) const;
    /// position（論理ピクセル）でストロークを始める
    void beginStroke(QPointF position);
    /// position（論理ピクセル）まで動いた分のスタンプを足す
    void continueStroke(QPointF position);
    /// ストロークを終える（次のフレームで、塗った分をレイヤーに書き込む）
    void endStroke();
    /// 次に描くフレームのストローク（無ければ作る）
    core::StrokeFrame& pendingStroke();
    /// 計測：スタンプを生んだ入力を今受けたことにする（計測していなければ何もしない）
    void recordStrokeInput(std::size_t stamps);
    /// 計測：終わった GPU の処理の結果を集め、ストロークの分がそろったらログに出す
    void collectStrokeTiming();
    /// 計測：ここまでの結果をログに出して、計測を終える
    void reportStrokeTiming();

    SurfaceFactory m_surfaceFactory;
    std::unique_ptr<rhi::Surface> m_surface;
    /// 前のフレームの結果（変わったときだけログに出す）
    rhi::FrameResult m_lastFrameResult = rhi::FrameResult::Presented;

    core::OrbitCamera m_camera;
    std::optional<core::Bounds> m_sceneBounds;
    /// 次に描くときにフレーミングするか（大きさが決まってから縦横比を使うため）
    bool m_frameOnNextRender = false;
    DragMode m_dragMode = DragMode::None;
    /// 前のマウスの位置（論理ピクセル）
    QPointF m_lastMousePosition;
    /// ビューポートの上にあるマウスの位置（論理ピクセル）。外に出たら空
    std::optional<QPointF> m_hoverPosition;
    core::MeshBvh m_pickingBvh;
    core::Brush m_brush;
    /// 塗っているストロークのブラシ（ストロークの間は変えない）
    core::Brush m_strokeBrush;
    bool m_paintEnabled = false;
    std::optional<core::Channel> m_displayChannel;
    /// 環境光を回した角度（ラジアン。保存しない）
    float m_environmentRotation = 0.0F;
    /// 塗っているストロークの補間（物理ピクセル）
    core::StrokeInterpolator m_strokeInterpolator;
    /// 次に描くフレームに載せるストローク（塗っていないフレームでは空）
    std::optional<core::StrokeFrame> m_pendingStroke;

    bool m_strokeTimingEnabled = false;
    /// 測っているストローク（測っていなければ空）
    std::optional<core::StrokeTiming> m_strokeTiming;
    /// 測っているストロークの終わりを描いたか（残りは GPU の結果を待つだけ）
    bool m_strokeTimingEnded = false;
    std::uint64_t m_nextTimingId = 0;
    /// ストロークの後は描かないので、残りの GPU の結果をこのタイマーで見に行く
    QTimer m_timingPoll;
    int m_timingPollCount = 0;
};

} // namespace ppa3d::viewport
