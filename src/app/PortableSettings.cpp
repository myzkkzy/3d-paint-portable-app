#include "app/PortableSettings.h"

#include <QCoreApplication>
#include <QDir>

namespace ppa3d::app {

std::unique_ptr<QSettings> createPortableSettings()
{
    const QString path = QDir(QCoreApplication::applicationDirPath()).filePath("settings.ini");
    return std::make_unique<QSettings>(path, QSettings::IniFormat);
}

QString portableLogFilePath()
{
    return QDir(QCoreApplication::applicationDirPath()).filePath("logs/3DPPA.log");
}

QString portableAutosaveFolder()
{
    return QDir(QCoreApplication::applicationDirPath()).filePath("autosave");
}

} // namespace ppa3d::app
