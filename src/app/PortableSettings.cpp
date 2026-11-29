#include "app/PortableSettings.h"

#include <QCoreApplication>
#include <QDir>

namespace p3d::app {

std::unique_ptr<QSettings> createPortableSettings()
{
    const QString path = QDir(QCoreApplication::applicationDirPath()).filePath("settings.ini");
    return std::make_unique<QSettings>(path, QSettings::IniFormat);
}

} // namespace p3d::app
