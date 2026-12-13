// 最近使ったファイルと、ドロップで開くファイル（#100、ADR-061）

#include "app/RecentFiles.h"

#include <gtest/gtest.h>

#include <QDir>
#include <QFile>
#include <QList>
#include <QMimeData>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>

namespace {

using ppa3d::app::addRecentFile;
using ppa3d::app::clearRecentFiles;
using ppa3d::app::droppedOpenableFile;
using ppa3d::app::isOpenableFile;
using ppa3d::app::kMaxRecentFiles;
using ppa3d::app::recentFiles;
using ppa3d::app::removeMissingRecentFiles;
using ppa3d::app::removeRecentFile;

/// path に空のファイルを作り、その絶対パス（区切りは /）を返す
QString touch(const QString& path)
{
    QFile file(path);
    EXPECT_TRUE(file.open(QIODevice::WriteOnly));
    return QDir::cleanPath(path);
}

/// paths のファイルをドロップしたときに開くファイル
QString droppedFiles(const QStringList& paths)
{
    QList<QUrl> urls;
    for (const QString& path : paths) {
        urls.append(QUrl::fromLocalFile(path));
    }
    QMimeData data;
    data.setUrls(urls);
    return droppedOpenableFile(data);
}

} // namespace

TEST(RecentFilesTest, NewestComesFirstAndReopeningMovesToTheTop)
{
    const QTemporaryDir root;
    QSettings settings(root.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    const QString first = root.filePath(QStringLiteral("a.obj"));
    const QString second = root.filePath(QStringLiteral("b.3dppa"));

    EXPECT_TRUE(recentFiles(settings).isEmpty());
    addRecentFile(settings, first);
    addRecentFile(settings, second);
    EXPECT_EQ(recentFiles(settings), (QStringList{second, first}));

    // 大文字と小文字だけが違うパスは、同じファイルとして先頭に移す
    addRecentFile(settings, first.toUpper());
    const QStringList paths = recentFiles(settings);
    ASSERT_EQ(paths.size(), 2);
    EXPECT_EQ(paths.front().compare(first, Qt::CaseInsensitive), 0);
    EXPECT_EQ(paths.back(), second);
}

TEST(RecentFilesTest, KeepsOnlyTheNewestFiles)
{
    const QTemporaryDir root;
    QSettings settings(root.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    for (int i = 0; i < kMaxRecentFiles + 3; ++i) {
        addRecentFile(settings, root.filePath(QStringLiteral("model%1.obj").arg(i)));
    }
    const QStringList paths = recentFiles(settings);
    ASSERT_EQ(paths.size(), kMaxRecentFiles);
    EXPECT_EQ(paths.front(), root.filePath(QStringLiteral("model%1.obj").arg(kMaxRecentFiles + 2)));
    EXPECT_EQ(paths.back(), root.filePath(QStringLiteral("model3.obj")));
}

TEST(RecentFilesTest, IsSavedInTheSettingsFile)
{
    const QTemporaryDir root;
    const QString ini = root.filePath(QStringLiteral("settings.ini"));
    // カンマを含むパスも、そのまま読み戻せる
    const QString path = root.filePath(QStringLiteral("a, b.glb"));
    {
        QSettings settings(ini, QSettings::IniFormat);
        addRecentFile(settings, path);
    }
    QSettings reopened(ini, QSettings::IniFormat);
    EXPECT_EQ(recentFiles(reopened), QStringList{path});
}

TEST(RecentFilesTest, SkipsEmptyAndDuplicateEntriesWrittenByHand)
{
    const QTemporaryDir root;
    const QString ini = root.filePath(QStringLiteral("settings.ini"));
    const QString path = root.filePath(QStringLiteral("a.obj"));
    {
        QFile file(ini);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write("[recentFiles]\n1\\path=" + path.toUtf8()
                   + "\n2\\path=\n3\\path=" + path.toUpper().toUtf8() + "\nsize=3\n");
    }
    QSettings settings(ini, QSettings::IniFormat);
    EXPECT_EQ(recentFiles(settings), QStringList{path});
}

TEST(RecentFilesTest, RemovesFilesThatNoLongerExist)
{
    const QTemporaryDir root;
    QSettings settings(root.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    const QString kept = touch(root.filePath(QStringLiteral("kept.obj")));
    const QString deleted = touch(root.filePath(QStringLiteral("deleted.3dppa")));
    addRecentFile(settings, kept);
    addRecentFile(settings, deleted);
    addRecentFile(settings, root.path()); // フォルダは開けない

    EXPECT_TRUE(removeMissingRecentFiles(settings));
    EXPECT_EQ(recentFiles(settings), (QStringList{deleted, kept}));
    ASSERT_TRUE(QFile::remove(deleted));
    EXPECT_TRUE(removeMissingRecentFiles(settings));
    EXPECT_EQ(recentFiles(settings), QStringList{kept});
    EXPECT_FALSE(removeMissingRecentFiles(settings));
}

TEST(RecentFilesTest, RemoveAndClear)
{
    const QTemporaryDir root;
    QSettings settings(root.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    const QString first = root.filePath(QStringLiteral("a.obj"));
    const QString second = root.filePath(QStringLiteral("b.obj"));
    addRecentFile(settings, first);
    addRecentFile(settings, second);

    EXPECT_TRUE(removeRecentFile(settings, second.toUpper()));
    EXPECT_EQ(recentFiles(settings), QStringList{first});
    EXPECT_FALSE(removeRecentFile(settings, second));
    clearRecentFiles(settings);
    EXPECT_TRUE(recentFiles(settings).isEmpty());
    EXPECT_FALSE(settings.childGroups().contains(QStringLiteral("recentFiles")));
}

TEST(RecentFilesTest, OpensProjectsAndSupportedModelsByExtension)
{
    EXPECT_TRUE(isOpenableFile(QStringLiteral("C:/work/a.3DPPA")));
    EXPECT_TRUE(isOpenableFile(QStringLiteral("a.gltf")));
    EXPECT_TRUE(isOpenableFile(QStringLiteral("a.GLB")));
    EXPECT_TRUE(isOpenableFile(QStringLiteral("a.obj")));
    EXPECT_TRUE(isOpenableFile(QStringLiteral("a.fbx")));
    EXPECT_FALSE(isOpenableFile(QStringLiteral("a.png")));
    EXPECT_FALSE(isOpenableFile(QStringLiteral("a.3dppa.tmp")));
    EXPECT_FALSE(isOpenableFile(QStringLiteral("obj")));
}

TEST(RecentFilesTest, AcceptsOnlyOneOpenableDroppedFile)
{
    const QTemporaryDir root;
    const QString model = touch(root.filePath(QStringLiteral("a.obj")));
    const QString project = touch(root.filePath(QStringLiteral("b.3dppa")));
    const QString image = touch(root.filePath(QStringLiteral("c.png")));

    EXPECT_EQ(droppedFiles({model}), model);
    EXPECT_EQ(droppedFiles({project}), project);
    EXPECT_TRUE(droppedFiles({image}).isEmpty());
    EXPECT_TRUE(droppedFiles({model, project}).isEmpty());
    EXPECT_TRUE(droppedFiles({root.filePath(QStringLiteral("missing.obj"))}).isEmpty());

    QMimeData web;
    web.setUrls({QUrl(QStringLiteral("https://example.com/a.obj"))});
    EXPECT_TRUE(droppedOpenableFile(web).isEmpty());
    QMimeData text;
    text.setText(model);
    EXPECT_TRUE(droppedOpenableFile(text).isEmpty());
}
