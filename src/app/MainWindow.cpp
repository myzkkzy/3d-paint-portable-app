#include "app/MainWindow.h"

#include "app/PortableSettings.h"

#include <QApplication>
#include <QCloseEvent>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QSettings>
#include <QStatusBar>

namespace p3d::app {

namespace {

// 初回起動時（settings.ini に位置が無いとき）のウィンドウサイズ
constexpr int kDefaultWidth = 1280;
constexpr int kDefaultHeight = 800;

} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
    , m_settings(createPortableSettings())
{
    setWindowTitle(QApplication::applicationName());
    resize(kDefaultWidth, kDefaultHeight);

    // M1b で ViewportWidget（Vulkan の描画先）に置き換える
    // UI 文字列は tr() で書き、元の文字列は英語（ADR-011）。日本語は 1.0 で翻訳ファイルから与える
    auto* placeholder = new QLabel(tr("Viewport (replaced with Vulkan rendering in M1)"), this);
    placeholder->setAlignment(Qt::AlignCenter);
    placeholder->setStyleSheet("background-color: #2b2b2b; color: #888888;");
    setCentralWidget(placeholder);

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

    QMenu* help_menu = menuBar()->addMenu(tr("&Help"));
    QAction* about_action = help_menu->addAction(
        tr("&About %1").arg(QApplication::applicationName()));
    connect(about_action, &QAction::triggered, this, &MainWindow::showAbout);
}

void MainWindow::createStatusBar()
{
    m_gpuLabel = new QLabel(tr("GPU: not initialized"), this);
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
           "See the <i>licenses</i> folder for third-party licenses.")
            .arg(QApplication::applicationName(),
                 QApplication::applicationVersion(),
                 QString::fromLatin1(qVersion())));
}

} // namespace p3d::app
