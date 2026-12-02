#include "app/QtLogBridge.h"

#include "core/Log.h"

#include <QByteArray>
#include <QString>

#include <cstring>
#include <string_view>

namespace ppa3d::app {

namespace {

core::LogLevel toLogLevel(QtMsgType type) noexcept
{
    switch (type) {
    case QtDebugMsg:
        return core::LogLevel::Debug;
    case QtInfoMsg:
        return core::LogLevel::Info;
    case QtWarningMsg:
        return core::LogLevel::Warning;
    case QtCriticalMsg:
        return core::LogLevel::Error;
    case QtFatalMsg:
        return core::LogLevel::Critical;
    }
    return core::LogLevel::Info;
}

void handleQtMessage(QtMsgType type, const QMessageLogContext& context, const QString& message)
{
    const core::LogLevel level = toLogLevel(type);
    if (!core::shouldLog(level)) {
        return;
    }
    // 分類は Qt のカテゴリ（qt.qpa.window など）。既定のカテゴリ（"default"）は "qt" にまとめる
    std::string_view category = "qt";
    if (context.category != nullptr && std::strcmp(context.category, "default") != 0) {
        category = context.category;
    }
    const QByteArray utf8 = message.toUtf8();
    core::writeLog(level,
                   category,
                   std::string_view(utf8.constData(), static_cast<std::size_t>(utf8.size())));
    // QtFatalMsg の場合は、このハンドラから戻った後に Qt が異常終了させる
}

} // namespace

QtLogBridge::QtLogBridge()
    : m_previous(qInstallMessageHandler(handleQtMessage))
{}

QtLogBridge::~QtLogBridge()
{
    qInstallMessageHandler(m_previous);
}

} // namespace ppa3d::app
