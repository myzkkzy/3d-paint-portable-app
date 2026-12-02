#pragma once

#include "viewport/ViewportWidget.h"

#include <QMainWindow>
#include <QString>

#include <memory>

class QSettings;
class QLabel;

namespace ppa3d::app {

/// 使用中の GPU の表示用の情報（N-06）。文字列は表示する形に整えたもの
struct GpuDisplayInfo
{
    QString name;          ///< 例："NVIDIA GeForce RTX 3060"
    QString type;          ///< 例："Discrete GPU"（翻訳済み）
    QString vulkanVersion; ///< GPU が対応している Vulkan の版。例："1.4.341"
    QString apiVersion;    ///< アプリが使う Vulkan の版。例："1.3.0"
    QString driver;        ///< 例："NVIDIA 610.88"
};

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(GpuDisplayInfo gpu,
               viewport::SurfaceFactory surface_factory,
               QWidget* parent = nullptr);
    ~MainWindow() override;

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;
    MainWindow(MainWindow&&) = delete;
    MainWindow& operator=(MainWindow&&) = delete;

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void createMenus();
    void createStatusBar();
    void restoreWindowState();
    void saveWindowState();
    void showAbout();

    std::unique_ptr<QSettings> m_settings;
    GpuDisplayInfo m_gpu;
    QLabel* m_gpuLabel = nullptr; ///< ステータスバーの GPU 名と Vulkan・ドライバの版
};

} // namespace ppa3d::app
