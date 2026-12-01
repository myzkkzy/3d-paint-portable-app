#include "app/MainWindow.h"
#include "app/PortableSettings.h"
#include "app/QtLogBridge.h"
#include "core/Log.h"
#include "core/Version.h"

#include <QApplication>
#include <QDir>
#include <QString>
#include <QSysInfo>

#include <cstdlib>
#include <exception>
#include <filesystem>

namespace {

p3d::core::LogConfig makeLogConfig()
{
    p3d::core::LogConfig config;
#ifdef NDEBUG
    config.level = p3d::core::LogLevel::Info;
#else
    config.level = p3d::core::LogLevel::Debug;
#endif
    config.file = std::filesystem::path(p3d::app::portableLogFilePath().toStdWString());
    return config;
}

/// アプリ本体。main から例外を漏らさないように分けている
int run(int argc, char** argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(
        QString::fromUtf8(p3d::core::kAppName.data(),
                          static_cast<qsizetype>(p3d::core::kAppName.size())));
    QApplication::setApplicationVersion(
        QString::fromUtf8(p3d::core::versionString().data(),
                          static_cast<qsizetype>(p3d::core::versionString().size())));

    // ログ（ADR-016）：Qt のログもここに流す。破棄は逆順（ブリッジ → セッション）
    const p3d::core::LogSession log_session(makeLogConfig());
    const p3d::app::QtLogBridge qt_log_bridge;

    namespace log = p3d::core::log;
    try {
        log::info("app", "{} {} started", p3d::core::kAppName, p3d::core::versionString());
        log::info("app", "Qt {} ({})", qVersion(), QSysInfo::buildAbi().toStdString());
        log::info("app",
                  "OS {} ({})",
                  QSysInfo::prettyProductName().toStdString(),
                  QSysInfo::currentCpuArchitecture().toStdString());
        if (log_session.fileEnabled()) {
            log::info("app",
                      "Log file: {}",
                      QDir::toNativeSeparators(p3d::app::portableLogFilePath()).toStdString());
        }

        int exit_code = 0;
        {
            p3d::app::MainWindow window;
            window.show();
            exit_code = QApplication::exec();
        }
        log::info("app", "Exited with code {}", exit_code);
        return exit_code;
    } catch (const std::exception& e) {
        log::critical("app", "Unhandled exception: {}", e.what());
        return EXIT_FAILURE;
    }
}

} // namespace

int main(int argc, char* argv[])
{
    try {
        return run(argc, argv);
    } catch (...) {
        // ログを開始する前（QApplication・LogSession の作成）の失敗。出力先が無いので終了だけする
        return EXIT_FAILURE;
    }
}
