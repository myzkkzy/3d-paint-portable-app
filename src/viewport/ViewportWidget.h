#pragma once

// Vulkan の描画先になるネイティブウィンドウ（#23、#24、#25。architecture.md 3 章）
//   Qt の描画（QPainter）は使わず、ウィンドウのハンドル（HWND）を rhi に渡して surface を作る。
//   Vulkan のヘッダは使わない（surface の実体は app から渡された生成関数が作る）。
//   描くのは必要なときだけ（Qt の paintEvent：表示・露出・リサイズ・update()）。
//   カメラの操作（#33、ADR-027）：マウスの入力をここで core::OrbitCamera の操作に直し、
//   カメラを rhi::FrameDesc に載せて描く。

#include "core/Bounds.h"
#include "core/OrbitCamera.h"
#include "rhi/Surface.h"

#include <QPointF>
#include <QWidget>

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

    /// マウスのドラッグで何をするか
    enum class DragMode : std::uint8_t {
        None,
        Orbit, ///< 中ボタン、Alt＋左ボタン
        Pan,   ///< Shift＋中ボタン、右ボタン
    };

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    void createSurface();
    void destroySurface();
    void renderFrame();
    /// 画面の縦横比（幅 ÷ 高さ。大きさが無ければ 1）
    [[nodiscard]] float aspectRatio() const;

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
};

} // namespace ppa3d::viewport
