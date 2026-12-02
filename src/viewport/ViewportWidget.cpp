#include "viewport/ViewportWidget.h"

#include "core/Log.h"

#include <QEvent>
#include <QPlatformSurfaceEvent>
#include <QWindow>

#include <algorithm>
#include <cstdint>
#include <exception>
#include <string_view>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace ppa3d::viewport {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "viewport";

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
        return;
    }
    // 大きさは物理ピクセル（高 DPI の拡大率を掛ける）
    const qreal ratio = devicePixelRatio();
    rhi::FrameDesc frame;
    frame.width = static_cast<std::uint32_t>(std::max(0, qRound(width() * ratio)));
    frame.height = static_cast<std::uint32_t>(std::max(0, qRound(height() * ratio)));
    frame.clearColor = kBackgroundColor;

    // swapchain の作り直し（リサイズ・OUT_OF_DATE・SUBOPTIMAL）は Surface の中で行う
    const rhi::FrameResult result = m_surface->renderFrame(frame);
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
