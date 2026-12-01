#include "app/MainWindow.h"
#include "app/PortableSettings.h"
#include "app/QtLogBridge.h"
#include "core/Log.h"
#include "core/Version.h"
#include "rhi/vulkan/Instance.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QMessageBox>
#include <QString>
#include <QSysInfo>
#include <QVersionNumber>

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>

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

p3d::rhi::vk::InstanceDesc makeInstanceDesc()
{
    p3d::rhi::vk::InstanceDesc desc;
    desc.applicationName = QApplication::applicationName().toStdString();
    const QVersionNumber version = QVersionNumber::fromString(QApplication::applicationVersion());
    desc.applicationVersion
        = VK_MAKE_API_VERSION(0,
                              static_cast<std::uint32_t>(version.majorVersion()),
                              static_cast<std::uint32_t>(version.minorVersion()),
                              static_cast<std::uint32_t>(version.microVersion()));
    return desc;
}

/// Vulkan を初期化できなかったときに利用者へ見せる文言（N-06）
QString vulkanInitErrorText(p3d::rhi::vk::InitErrorCode code)
{
    using p3d::rhi::vk::InitErrorCode;
    QString reason;
    switch (code) {
    case InitErrorCode::LoaderNotFound:
        reason = QCoreApplication::translate("Startup", "Vulkan is not available on this computer.");
        break;
    case InitErrorCode::ApiVersionTooOld:
        reason = QCoreApplication::translate(
            "Startup",
            "This application requires a GPU and graphics driver that support Vulkan 1.3.");
        break;
    case InitErrorCode::CreateFailed:
        reason = QCoreApplication::translate("Startup", "Failed to initialize Vulkan.");
        break;
    }
    return reason + QStringLiteral("\n\n")
           + QCoreApplication::translate(
               "Startup", "Install or update the graphics driver. See the log file for details.");
}

/// Vulkan の instance を作る。失敗したら理由を表示して nullptr を返す
std::unique_ptr<p3d::rhi::vk::Instance> createVulkanInstance()
{
    try {
        return p3d::rhi::vk::Instance::create(makeInstanceDesc());
    } catch (const p3d::rhi::vk::InitError& e) {
        p3d::core::log::critical("app", "Vulkan initialization failed: {}", e.what());
        QMessageBox::critical(nullptr,
                              QApplication::applicationName(),
                              vulkanInitErrorText(e.code()));
        return nullptr;
    }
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

        // Vulkan は MainWindow より先に作り、後に破棄する
        const std::unique_ptr<p3d::rhi::vk::Instance> vulkan_instance = createVulkanInstance();
        if (!vulkan_instance) {
            return EXIT_FAILURE;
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
