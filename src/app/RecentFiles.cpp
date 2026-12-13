#include "app/RecentFiles.h"

#include "io/ProjectJson.h"

#include <QDir>
#include <QFileInfo>
#include <QList>
#include <QMimeData>
#include <QSettings>
#include <QUrl>

#include <algorithm>
#include <array>

namespace ppa3d::app {

namespace {

constexpr const char* kRecentFilesGroup = "recentFiles";
constexpr const char* kPathKey = "path";

/// io::AssimpImporter が受け付ける拡張子（開くダイアログの絞り込みと同じ）
constexpr std::array<const char*, 4> kModelExtensions{".gltf", ".glb", ".obj", ".fbx"};

/// 比べ・書くときの形（絶対パス、区切りは /）
QString normalized(const QString& path)
{
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

bool samePath(const QString& left, const QString& right)
{
    return left.compare(right, Qt::CaseInsensitive) == 0;
}

void writeRecentFiles(QSettings& settings, const QStringList& paths)
{
    settings.remove(QString::fromLatin1(kRecentFilesGroup));
    if (!paths.isEmpty()) {
        settings.beginWriteArray(QString::fromLatin1(kRecentFilesGroup),
                                 static_cast<int>(paths.size()));
        for (int i = 0; i < paths.size(); ++i) {
            settings.setArrayIndex(i);
            settings.setValue(QString::fromLatin1(kPathKey), paths.at(i));
        }
        settings.endArray();
    }
    settings.sync();
}

} // namespace

QStringList recentFiles(QSettings& settings)
{
    QStringList paths;
    const int size = settings.beginReadArray(QString::fromLatin1(kRecentFilesGroup));
    for (int i = 0; i < size && paths.size() < kMaxRecentFiles; ++i) {
        settings.setArrayIndex(i);
        const QString path = settings.value(QString::fromLatin1(kPathKey)).toString();
        if (path.isEmpty()) {
            continue;
        }
        const QString file = normalized(path);
        if (std::ranges::none_of(paths,
                                 [&](const QString& known) { return samePath(known, file); })) {
            paths.append(file);
        }
    }
    settings.endArray();
    return paths;
}

void addRecentFile(QSettings& settings, const QString& path)
{
    const QString file = normalized(path);
    QStringList paths = recentFiles(settings);
    paths.removeIf([&](const QString& known) { return samePath(known, file); });
    paths.prepend(file);
    while (paths.size() > kMaxRecentFiles) {
        paths.removeLast();
    }
    writeRecentFiles(settings, paths);
}

bool removeRecentFile(QSettings& settings, const QString& path)
{
    const QString file = normalized(path);
    QStringList paths = recentFiles(settings);
    if (paths.removeIf([&](const QString& known) { return samePath(known, file); }) == 0) {
        return false;
    }
    writeRecentFiles(settings, paths);
    return true;
}

bool removeMissingRecentFiles(QSettings& settings)
{
    QStringList paths = recentFiles(settings);
    if (paths.removeIf([](const QString& known) { return !QFileInfo(known).isFile(); }) == 0) {
        return false;
    }
    writeRecentFiles(settings, paths);
    return true;
}

void clearRecentFiles(QSettings& settings)
{
    writeRecentFiles(settings, {});
}

bool isOpenableFile(const QString& path)
{
    if (path.endsWith(QString::fromUtf8(io::kProjectExtension), Qt::CaseInsensitive)) {
        return true;
    }
    return std::ranges::any_of(kModelExtensions, [&](const char* extension) {
        return path.endsWith(QString::fromLatin1(extension), Qt::CaseInsensitive);
    });
}

QString droppedOpenableFile(const QMimeData& data)
{
    if (!data.hasUrls()) {
        return {};
    }
    const QList<QUrl> urls = data.urls();
    // 複数のファイルは開かない（どれを開くか分からない）
    if (urls.size() != 1 || !urls.front().isLocalFile()) {
        return {};
    }
    const QString path = urls.front().toLocalFile();
    return isOpenableFile(path) && QFileInfo(path).isFile() ? path : QString();
}

} // namespace ppa3d::app
