#pragma once

#include <QMainWindow>

#include <memory>

class QSettings;
class QLabel;

namespace p3d::app {

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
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
    QLabel* m_gpuLabel = nullptr; ///< M1a で GPU 名を表示する
};

} // namespace p3d::app
