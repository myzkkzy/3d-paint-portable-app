#include "app/MainWindow.h"
#include "core/Version.h"

#include <QApplication>
#include <QString>

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(
        QString::fromUtf8(p3d::core::kAppName.data(),
                          static_cast<qsizetype>(p3d::core::kAppName.size())));
    QApplication::setApplicationVersion(
        QString::fromUtf8(p3d::core::versionString().data(),
                          static_cast<qsizetype>(p3d::core::versionString().size())));

    p3d::app::MainWindow window;
    window.show();
    return QApplication::exec();
}
