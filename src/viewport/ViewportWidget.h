#pragma once

// Vulkan の描画先になるネイティブウィンドウ（#23、#24、#25。architecture.md 3 章）
//   Qt の描画（QPainter）は使わず、ウィンドウのハンドル（HWND）を rhi に渡して surface を作る。
//   Vulkan のヘッダは使わない（surface の実体は app から渡された生成関数が作る）。
//   描くのは必要なときだけ（Qt の paintEvent：表示・露出・リサイズ・update()）。

#include "rhi/Surface.h"

#include <QWidget>

#include <functional>
#include <memory>

class QPaintEngine;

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

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    void createSurface();
    void destroySurface();
    void renderFrame();

    SurfaceFactory m_surfaceFactory;
    std::unique_ptr<rhi::Surface> m_surface;
    /// 前のフレームの結果（変わったときだけログに出す）
    rhi::FrameResult m_lastFrameResult = rhi::FrameResult::Presented;
};

} // namespace ppa3d::viewport
