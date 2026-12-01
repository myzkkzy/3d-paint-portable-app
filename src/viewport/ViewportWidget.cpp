#include "viewport/ViewportWidget.h"

#include "core/Log.h"

#include <QEvent>
#include <QPlatformSurfaceEvent>
#include <QWindow>

#include <exception>
#include <string_view>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace p3d::viewport {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "viewport";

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
    // 描画は Vulkan で行う（#24 以降）。Qt には何も描かせない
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

} // namespace p3d::viewport
