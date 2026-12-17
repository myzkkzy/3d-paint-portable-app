#include "viewport/ViewportWidget.h"

#include "core/Bounds.h"
#include "core/Brush.h"
#include "core/Lighting.h"
#include "core/Log.h"
#include "core/MeshBvh.h"
#include "core/OrbitCamera.h"
#include "core/Ray.h"
#include "core/StrokeSample.h"
#include "core/StrokeTiming.h"

#include <QEvent>
#include <QMouseEvent>
#include <QPlatformSurfaceEvent>
#include <QWheelEvent>
#include <QWindow>

#include <glm/trigonometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace ppa3d::viewport {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "viewport";

/// オービットの速さ：1 論理ピクセルで回る角度（900 ピクセルのドラッグで 1 周）
constexpr float kOrbitRadiansPerPixel = glm::radians(0.4F);
/// ホイールの 1 段（角度 15°）の angleDelta の値（Qt の約束）
constexpr float kWheelStepAngle = 120.0F;
/// ブラシカーソルの輪の線の太さ（論理ピクセル）
constexpr float kBrushCursorLineWidth = 1.5F;
/// ストロークの後に GPU の計測の結果を見に行く間隔と、あきらめるまでの回数（合わせて 1 秒）
constexpr std::chrono::milliseconds kTimingPollInterval{10};
constexpr int kMaxTimingPolls = 100;

/// 押したボタンと修飾キーから、ドラッグで何をするかを決める（ADR-027）
ViewportWidget::DragMode dragModeFor(Qt::MouseButton button,
                                     Qt::KeyboardModifiers modifiers,
                                     bool paint_enabled)
{
    using DragMode = ViewportWidget::DragMode;
    switch (button) {
    case Qt::MiddleButton:
        return modifiers.testFlag(Qt::ShiftModifier) ? DragMode::Pan : DragMode::Orbit;
    case Qt::RightButton:
        // Shift＋右ボタンで環境光を回す（#107、ADR-073。Substance 3D Painter と同じ操作）
        return modifiers.testFlag(Qt::ShiftModifier) ? DragMode::RotateLight : DragMode::Pan;
    case Qt::LeftButton:
        // 左ボタンはペイントに使う。Alt を押しているときだけカメラを回す（中ボタンの無いマウス向け）
        if (modifiers.testFlag(Qt::AltModifier)) {
            return DragMode::Orbit;
        }
        return paint_enabled ? DragMode::Paint : DragMode::None;
    default:
        return DragMode::None;
    }
}

/// 背景色（#2b2b2b をリニアにした値。ADR-012）
constexpr rhi::Color kBackgroundColor{.r = 0.0242F, .g = 0.0242F, .b = 0.0242F, .a = 1.0F};

std::string_view frameResultName(rhi::FrameResult result) noexcept
{
    switch (result) {
    case rhi::FrameResult::Presented:
        return "presented";
    case rhi::FrameResult::Skipped:
        return "skipped";
    case rhi::FrameResult::OutOfDate:
        return "out of date";
    case rhi::FrameResult::Failed:
        return "failed";
    }
    return "unknown";
}

/// ウィンドウのハンドルを rhi に渡す形にする
rhi::SurfaceDesc makeSurfaceDesc(WId window_id)
{
    rhi::SurfaceDesc desc;
#ifdef _WIN32
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
    auto* hwnd = reinterpret_cast<HWND>(window_id);
    desc.window = hwnd;
    // ウィンドウを作ったモジュール（Qt がウィンドウクラスを登録したモジュール）
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
    desc.instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE));
#else
    static_cast<void>(window_id); // Windows 以外は未対応（ADR-004）
#endif
    return desc;
}

} // namespace

ViewportWidget::ViewportWidget(SurfaceFactory surface_factory, QWidget* parent)
    : QWidget(parent)
    , m_surfaceFactory(std::move(surface_factory))
{
    // 自分専用のネイティブウィンドウを持ち、Qt の背景描画と QPainter を使わない
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_DontCreateNativeAncestors); // 親のウィジェットまでネイティブにしない
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::StrongFocus);
    // ボタンを押していなくても mouseMoveEvent を受ける（ブラシカーソル。#80）
    setMouseTracking(true);

    m_timingPoll.setInterval(kTimingPollInterval);
    connect(&m_timingPoll, &QTimer::timeout, this, [this] {
        ++m_timingPollCount;
        collectStrokeTiming();
    });
}

ViewportWidget::~ViewportWidget()
{
    // QWidget のデストラクタがウィンドウを破棄する前に、surface を破棄する
    destroySurface();
}

bool ViewportWidget::event(QEvent* event)
{
    // ネイティブウィンドウが作り直されたら（親の付け替えなど）、新しいウィンドウで surface を作り直す
    if (event->type() == QEvent::WinIdChange) {
        destroySurface();
        if (isVisible()) {
            createSurface();
        }
    }
    return QWidget::event(event);
}

bool ViewportWidget::eventFilter(QObject* watched, QEvent* event)
{
    // ウィンドウが破棄される直前に surface を破棄する（surface はウィンドウより先に破棄する）
    if (watched == windowHandle() && event->type() == QEvent::PlatformSurface) {
        const auto* surface_event = dynamic_cast<const QPlatformSurfaceEvent*>(event);
        if (surface_event != nullptr
            && surface_event->surfaceEventType()
                   == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
            destroySurface();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ViewportWidget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (!m_surface) {
        createSurface();
    }
}

void ViewportWidget::paintEvent(QPaintEvent* /*event*/)
{
    // Qt には何も描かせず、Vulkan で 1 フレーム描く
    renderFrame();
}

void ViewportWidget::mousePressEvent(QMouseEvent* event)
{
    if (m_dragMode != DragMode::None) {
        return; // ドラッグ中に別のボタンを押しても、最初の操作を続ける
    }
    m_dragMode = dragModeFor(event->button(), event->modifiers(), m_paintEnabled);
    if (m_dragMode == DragMode::None) {
        QWidget::mousePressEvent(event);
        return;
    }
    m_lastMousePosition = event->position();
    if (m_dragMode == DragMode::Paint) {
        beginStroke(event->position());
    }
    event->accept();
}

void ViewportWidget::mouseMoveEvent(QMouseEvent* event)
{
    m_hoverPosition = event->position();
    if (m_dragMode == DragMode::None) {
        update(); // ブラシカーソルを動かす
        QWidget::mouseMoveEvent(event);
        return;
    }
    if (m_dragMode == DragMode::Paint) {
        continueStroke(event->position());
        event->accept();
        update(); // ブラシカーソルを動かす
        return;
    }
    const QPointF delta = event->position() - m_lastMousePosition;
    m_lastMousePosition = event->position();
    const auto delta_x = static_cast<float>(delta.x());
    const auto delta_y = static_cast<float>(delta.y());
    if (m_dragMode == DragMode::Orbit) {
        // モデルがポインタについて回るように、カメラは逆に回す。下へドラッグすると上から見る向きになる
        m_camera.orbit(-delta_x * kOrbitRadiansPerPixel, delta_y * kOrbitRadiansPerPixel);
    } else if (m_dragMode == DragMode::RotateLight) {
        // 横の動きだけを使う。右へドラッグすると、正面から見て光が右へ回る（+Y のまわりに負の向き）
        m_environmentRotation = core::wrapEnvironmentRotation(
            m_environmentRotation - (delta_x * core::kEnvironmentRotationPerPixel));
    } else {
        m_camera.pan(glm::vec2(delta_x, delta_y), static_cast<float>(height()));
    }
    event->accept();
    update();
}

void ViewportWidget::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_dragMode != DragMode::None && event->buttons() == Qt::NoButton) {
        if (m_dragMode == DragMode::Paint) {
            continueStroke(event->position()); // 離した所まで塗る
            endStroke();
        }
        m_dragMode = DragMode::None;
        event->accept();
        update(); // カメラの操作の間は隠していたブラシカーソルを出す
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void ViewportWidget::wheelEvent(QWheelEvent* event)
{
    // 上（奥）へ回すと近づく。高精度のホイール・タッチパッドは 1 段より細かい値が来る
    const float steps = static_cast<float>(event->angleDelta().y()) / kWheelStepAngle;
    if (m_dragMode == DragMode::Paint) {
        event->accept(); // ストロークの間は視点を変えない（深度を描き直さないため。ADR-044）
        return;
    }
    if (steps == 0.0F) {
        QWidget::wheelEvent(event);
        return;
    }
    m_camera.zoom(steps);
    event->accept();
    update();
}

void ViewportWidget::leaveEvent(QEvent* event)
{
    m_hoverPosition.reset();
    update(); // ブラシカーソルを消す
    QWidget::leaveEvent(event);
}

void ViewportWidget::setPickingBvh(core::MeshBvh bvh)
{
    m_pickingBvh = std::move(bvh);
    update();
}

void ViewportWidget::setBrush(const core::Brush& brush)
{
    m_brush = core::Brush{.radius = core::clampBrushRadius(brush.radius),
                          .color = brush.color,
                          .opacity = core::clampBrushOpacity(brush.opacity),
                          .hardness = core::clampBrushHardness(brush.hardness),
                          .channels = core::clampPaintChannels(brush.channels)};
    update();
}

void ViewportWidget::resetEnvironmentRotation()
{
    m_environmentRotation = 0.0F;
    update();
}

void ViewportWidget::setDisplayChannel(std::optional<core::Channel> channel)
{
    m_displayChannel = channel;
    update();
}

void ViewportWidget::setPaintEnabled(bool enabled)
{
    m_paintEnabled = enabled;
    if (!enabled && m_dragMode == DragMode::Paint) {
        endStroke();
        m_dragMode = DragMode::None;
    }
}

void ViewportWidget::flushStroke()
{
    if (m_dragMode == DragMode::Paint) {
        endStroke();
        m_dragMode = DragMode::None;
    }
    if (m_pendingStroke) {
        renderFrame();
    }
}

void ViewportWidget::setStrokeTimingEnabled(bool enabled)
{
    m_strokeTimingEnabled = enabled;
}

void ViewportWidget::recordStrokeInput(std::size_t stamps)
{
    if (m_strokeTiming) {
        m_strokeTiming->addInput(core::TimingClock::now(), stamps);
    }
}

void ViewportWidget::collectStrokeTiming()
{
    if (!m_strokeTiming) {
        m_timingPoll.stop();
        return;
    }
    if (m_surface) {
        for (const rhi::FrameTiming& timing : m_surface->takeFrameTimings()) {
            m_strokeTiming->addGpuResult(timing.id, timing.gpuFinished, timing.gpuMilliseconds);
        }
    }
    if (!m_strokeTimingEnded) {
        return;
    }
    if (!m_strokeTiming->isWaitingForGpu() || m_timingPollCount >= kMaxTimingPolls) {
        reportStrokeTiming();
    } else if (!m_timingPoll.isActive()) {
        m_timingPoll.start();
    }
}

void ViewportWidget::reportStrokeTiming()
{
    m_timingPoll.stop();
    if (m_strokeTiming) {
        const qreal ratio = devicePixelRatio();
        log::info(kLogCategory,
                  "Stroke timing ({} x {}, brush radius {:.0f} px): {}",
                  qRound(width() * ratio),
                  qRound(height() * ratio),
                  static_cast<double>(m_strokeBrush.radius) * ratio,
                  core::describe(m_strokeTiming->report()));
    }
    m_strokeTiming.reset();
    m_strokeTimingEnded = false;
    m_timingPollCount = 0;
}

core::StrokeFrame& ViewportWidget::pendingStroke()
{
    if (!m_pendingStroke) {
        m_pendingStroke = core::StrokeFrame{.begins = false,
                                            .ends = false,
                                            .stamps = {},
                                            .color = m_strokeBrush.color,
                                            .opacity = m_strokeBrush.opacity,
                                            .hardness = m_strokeBrush.hardness,
                                            .channels = m_strokeBrush.channels};
    }
    return *m_pendingStroke;
}

core::StrokeSample ViewportWidget::strokeSample(QPointF position) const
{
    const auto ratio = static_cast<float>(devicePixelRatio());
    core::StrokeSample sample;
    sample.pos = glm::vec2(static_cast<float>(position.x()), static_cast<float>(position.y()))
                 * ratio;
    return sample;
}

void ViewportWidget::beginStroke(QPointF position)
{
    // 前のストロークの終わりをまだ描いていなければ、先に描く（1 つのフレームに 2 つのストロークを混ぜない）
    if (m_pendingStroke && m_pendingStroke->ends) {
        renderFrame();
        m_pendingStroke.reset();
    }
    reportStrokeTiming(); // 前のストロークの結果を待っていれば、そこまでの分を出す
    if (m_strokeTimingEnabled) {
        m_strokeTiming.emplace();
        recordStrokeInput(
            1); // 始点のスタンプ。チャンネルの確保（strokeStarted）の時間も遅延に入れる
    }
    emit strokeStarted();
    m_strokeBrush = m_brush;
    const float radius = m_strokeBrush.radius * static_cast<float>(devicePixelRatio());
    core::StrokeFrame& stroke = pendingStroke();
    stroke.begins = true;
    stroke.stamps.push_back(m_strokeInterpolator.begin(strokeSample(position), radius));
    update();
}

void ViewportWidget::continueStroke(QPointF position)
{
    const std::vector<core::BrushStamp> moved = m_strokeInterpolator.moveTo(strokeSample(position));
    if (moved.empty()) {
        return; // まだ次のスタンプの間隔に届かない
    }
    recordStrokeInput(moved.size());
    std::vector<core::BrushStamp>& stamps = pendingStroke().stamps;
    stamps.insert(stamps.end(), moved.begin(), moved.end());
}

void ViewportWidget::endStroke()
{
    core::StrokeFrame& stroke = pendingStroke();
    if (const std::optional<core::BrushStamp> last = m_strokeInterpolator.finish()) {
        stroke.stamps.push_back(*last);
        recordStrokeInput(1);
    }
    stroke.ends = true;
    emit strokeFinished();
    update();
}

std::optional<core::BrushCursor> ViewportWidget::brushCursor() const
{
    // カメラを動かしている間は隠す（塗っている間は出す）
    const bool moving_camera = m_dragMode == DragMode::Orbit || m_dragMode == DragMode::Pan
                               || m_dragMode == DragMode::RotateLight;
    if (!m_hoverPosition || moving_camera || width() <= 0 || height() <= 0) {
        return std::nullopt;
    }
    const glm::vec2 pixel{static_cast<float>(m_hoverPosition->x()),
                          static_cast<float>(m_hoverPosition->y())};
    const glm::vec2 size{static_cast<float>(width()), static_cast<float>(height())};
    // 円の中心がモデルの上にあるときだけ出す（モデルの外では出さない）
    if (!m_pickingBvh.raycast(core::viewportRay(m_camera.camera(), pixel, size))) {
        return std::nullopt;
    }
    // 描画は物理ピクセルなので、高 DPI の拡大率を掛ける
    const auto ratio = static_cast<float>(devicePixelRatio());
    return core::BrushCursor{.center = pixel * ratio,
                             .radius = m_brush.radius * ratio,
                             .lineWidth = kBrushCursorLineWidth * ratio};
}

void ViewportWidget::setSceneBounds(const core::Bounds& bounds)
{
    m_sceneBounds = bounds;
    m_frameOnNextRender = true;
    update();
}

void ViewportWidget::frameScene()
{
    if (!m_sceneBounds) {
        return;
    }
    m_frameOnNextRender = true;
    update();
}

float ViewportWidget::aspectRatio() const
{
    return height() > 0 ? static_cast<float>(width()) / static_cast<float>(height()) : 1.0F;
}

void ViewportWidget::createSurface()
{
    if (!m_surfaceFactory) {
        return;
    }
    const WId window_id = winId(); // ネイティブウィンドウが無ければここで作られる
    if (QWindow* window = windowHandle()) {
        window->removeEventFilter(this); // 重複して登録しない
        window->installEventFilter(this);
    }
    try {
        m_surface = m_surfaceFactory(makeSurfaceDesc(window_id));
    } catch (const std::exception& e) {
        // Qt のイベント処理から例外を出さない。描画できないまま続ける
        log::error(kLogCategory, "Cannot create the viewport surface: {}", e.what());
        m_surface.reset();
    }
}

void ViewportWidget::destroySurface()
{
    m_surface.reset();
}

void ViewportWidget::renderFrame()
{
    if (!m_surface) {
        // 描けないので、ストロークは捨てる
        if (std::exchange(m_pendingStroke, std::nullopt).value_or(core::StrokeFrame{}).ends) {
            emit strokeCommitted();
        }
        return;
    }
    // 大きさは物理ピクセル（高 DPI の拡大率を掛ける）
    const qreal ratio = devicePixelRatio();
    rhi::FrameDesc frame;
    frame.width = static_cast<std::uint32_t>(std::max(0, qRound(width() * ratio)));
    frame.height = static_cast<std::uint32_t>(std::max(0, qRound(height() * ratio)));
    frame.clearColor = kBackgroundColor;
    if (m_frameOnNextRender && m_sceneBounds && height() > 0) {
        m_camera.frame(*m_sceneBounds, aspectRatio());
        m_frameOnNextRender = false;
    }
    frame.camera = m_camera.camera();
    frame.brushCursor = brushCursor();
    frame.displayChannel = m_displayChannel;
    frame.environmentRotation = m_environmentRotation;
    // 描けなかったフレーム（最小化など）のストロークは捨てる。始めを捨てたストロークは render が塗らない
    frame.stroke = std::exchange(m_pendingStroke, std::nullopt);

    // swapchain の作り直し（リサイズ・OUT_OF_DATE・SUBOPTIMAL）は Surface の中で行う
    const bool stroke_ends = frame.stroke && frame.stroke->ends;
    if (m_strokeTiming && !m_strokeTimingEnded) {
        frame.timingId = m_nextTimingId++;
        m_strokeTiming->beginFrame(*frame.timingId, core::TimingClock::now());
    }
    const rhi::FrameResult result = m_surface->renderFrame(frame);
    if (stroke_ends) {
        emit strokeCommitted();
    }
    if (m_strokeTiming) {
        if (frame.timingId) {
            m_strokeTiming->endFrame(*frame.timingId,
                                     core::TimingClock::now(),
                                     result == rhi::FrameResult::Presented);
            m_strokeTimingEnded = stroke_ends;
        }
        collectStrokeTiming();
    }
    if (result != m_lastFrameResult) {
        log::debug(kLogCategory, "Frame {}", frameResultName(result));
        if (result == rhi::FrameResult::OutOfDate) {
            // 作り直してもまだ古かった（リサイズの途中など）。もう 1 回だけ描き直しを頼む。
            // 続けて OutOfDate なら頼まない（描き続けるループにしない）
            update();
        }
        m_lastFrameResult = result;
    }
}

} // namespace ppa3d::viewport
