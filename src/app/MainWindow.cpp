#include "app/MainWindow.h"

#include "app/PortableSettings.h"

#include <QApplication>
#include <QCloseEvent>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QSettings>
#include <QStatusBar>

#include <utility>

namespace ppa3d::app {

namespace {

// 初回起動時（settings.ini に位置が無いとき）のウィンドウサイズ
constexpr int kDefaultWidth = 1280;
constexpr int kDefaultHeight = 800;

} // namespace

MainWindow::MainWindow(GpuDisplayInfo gpu, viewport::SurfaceFactory surface_factory, QWidget* parent)
    : QMainWindow(parent)
    , m_settings(createPortableSettings())
    , m_gpu(std::move(gpu))
{
    setWindowTitle(QApplication::applicationName());
    resize(kDefaultWidth, kDefaultHeight);

    // 中央は Vulkan の描画先（ネイティブウィンドウ）
    // UI 文字列は tr() で書き、元の文字列は英語（ADR-011）。日本語は 1.0 で翻訳ファイルから与える
    m_viewport = new viewport::ViewportWidget(std::move(surface_factory), this);
    setCentralWidget(m_viewport);

    createMenus();
    createStatusBar();
    restoreWindowState();
}

MainWindow::~MainWindow() = default;

void MainWindow::closeEvent(QCloseEvent* event)
{
    saveWindowState();
    QMainWindow::closeEvent(event);
}

void MainWindow::createMenus()
{
    QMenu* file_menu = menuBar()->addMenu(tr("&File"));
    QAction* quit_action = file_menu->addAction(tr("E&xit"));
    quit_action->setShortcut(QKeySequence::Quit);
    connect(quit_action, &QAction::triggered, this, &QWidget::close);

    // カメラの操作（#33）。ドラッグとホイールは ViewportWidget が受ける
    QMenu* view_menu = menuBar()->addMenu(tr("&View"));
    QAction* frame_action = view_menu->addAction(tr("&Frame All"));
    frame_action->setShortcut(QKeySequence(Qt::Key_F));
    connect(frame_action, &QAction::triggered, m_viewport, &viewport::ViewportWidget::frameScene);

    QMenu* help_menu = menuBar()->addMenu(tr("&Help"));
    QAction* about_action = help_menu->addAction(
        tr("&About %1").arg(QApplication::applicationName()));
    connect(about_action, &QAction::triggered, this, &MainWindow::showAbout);
}

void MainWindow::createStatusBar()
{
    // 使用中の GPU と Vulkan・ドライバの版（N-06）。詳しい内容はツールチップと「バージョン情報」に出す
    m_gpuLabel
        = new QLabel(tr("%1 | Vulkan %2 | %3").arg(m_gpu.name, m_gpu.vulkanVersion, m_gpu.driver),
                     this);
    m_gpuLabel->setToolTip(
        tr("GPU: %1 (%2)\nVulkan supported by the GPU: %3\n"
           "Vulkan used by the application: %4\nDriver: %5")
            .arg(m_gpu.name, m_gpu.type, m_gpu.vulkanVersion, m_gpu.apiVersion, m_gpu.driver));
    statusBar()->addPermanentWidget(m_gpuLabel);
    statusBar()->showMessage(tr("Ready"));
}

void MainWindow::restoreWindowState()
{
    const QByteArray geometry = m_settings->value("window/geometry").toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    }
    const QByteArray state = m_settings->value("window/state").toByteArray();
    if (!state.isEmpty()) {
        restoreState(state);
    }
}

void MainWindow::saveWindowState()
{
    m_settings->setValue("window/geometry", saveGeometry());
    m_settings->setValue("window/state", saveState());
    m_settings->sync();
}

void MainWindow::showAbout()
{
    QMessageBox::about(
        this,
        tr("About %1").arg(QApplication::applicationName()),
        tr("<b>%1</b> %2<br><br>"
           "Portable 3D texture painting application<br><br>"
           "This application uses Qt %3 under the GNU LGPL v3.<br>"
           "Qt source code: <a href=\"https://download.qt.io/\">https://download.qt.io/</a><br>"
           "See the <i>licenses</i> folder for third-party licenses.<br><br>"
           "GPU: %4 (%5)<br>"
           "Vulkan: %6 (the application uses %7)<br>"
           "Driver: %8")
            .arg(QApplication::applicationName(),
                 QApplication::applicationVersion(),
                 QString::fromLatin1(qVersion()),
                 m_gpu.name.toHtmlEscaped(),
                 m_gpu.type.toHtmlEscaped(),
                 m_gpu.vulkanVersion.toHtmlEscaped(),
                 m_gpu.apiVersion.toHtmlEscaped(),
                 m_gpu.driver.toHtmlEscaped()));
}

} // namespace ppa3d::app
