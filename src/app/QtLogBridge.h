#pragma once

#include <QtGlobal>

namespace ppa3d::app {

/// Qt のログ（qDebug・qInfo・qWarning・qCritical・qFatal）を core のログの窓口に流す（ADR-016）。
/// 生存中だけ qInstallMessageHandler で差し替え、破棄時に元のハンドラへ戻す（RAII）。
/// core::LogSession より後に作り、先に破棄すること。
class QtLogBridge
{
public:
    QtLogBridge();
    ~QtLogBridge();

    QtLogBridge(const QtLogBridge&) = delete;
    QtLogBridge& operator=(const QtLogBridge&) = delete;
    QtLogBridge(QtLogBridge&&) = delete;
    QtLogBridge& operator=(QtLogBridge&&) = delete;

private:
    QtMessageHandler m_previous = nullptr;
};

} // namespace ppa3d::app
