// 自動保存のファイルと、異常終了の見分け（#99、ADR-060）

#include "app/AutosaveStore.h"

#include <gtest/gtest.h>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <vector>

namespace {

using ppa3d::app::AutosaveStore;
using ppa3d::app::RecoverableWork;

/// path に text を書く
bool writeFile(const QString& path, const QByteArray& text)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
}

/// 異常終了したセッションが残したファイル（ロックは無い）を作る
QString leaveCrashedSession(const QDir& folder, const QString& session, const QByteArray& info = {})
{
    const QString project = folder.filePath(QStringLiteral("session-%1.3dppa").arg(session));
    EXPECT_TRUE(writeFile(project, "zip"));
    if (!info.isEmpty()) {
        EXPECT_TRUE(
            writeFile(folder.filePath(QStringLiteral("session-%1.json").arg(session)), info));
    }
    return project;
}

QStringList filesIn(const QDir& folder)
{
    return folder.entryList(QDir::Files, QDir::Name);
}

} // namespace

TEST(AutosaveStoreTest, BeginLocksAndEndRemovesTheSessionFiles)
{
    const QTemporaryDir root;
    const QDir folder(root.filePath(QStringLiteral("autosave")));
    AutosaveStore store(folder.path());
    EXPECT_FALSE(store.isActive());
    EXPECT_TRUE(store.projectFile().isEmpty());
    ASSERT_TRUE(store.begin()); // フォルダも作る
    EXPECT_TRUE(store.isActive());
    EXPECT_TRUE(store.projectFile().startsWith(folder.path()));
    EXPECT_TRUE(store.projectFile().endsWith(QStringLiteral(".3dppa")));
    ASSERT_TRUE(writeFile(store.projectFile(), "zip"));
    ASSERT_TRUE(store.recordProject(QStringLiteral("C:/work/robot.3dppa")));
    EXPECT_EQ(filesIn(folder).size(), 3); // .3dppa・.json・.lock

    store.end();
    EXPECT_FALSE(store.isActive());
    EXPECT_TRUE(filesIn(folder).isEmpty());
}

TEST(AutosaveStoreTest, ARunningSessionIsNotRecoverable)
{
    const QTemporaryDir root;
    AutosaveStore running(root.path());
    ASSERT_TRUE(running.begin());
    ASSERT_TRUE(writeFile(running.projectFile(), "zip"));

    AutosaveStore other(root.path());
    ASSERT_TRUE(other.begin());
    EXPECT_TRUE(other.findRecoverable().empty());   // ロックを持っている
    EXPECT_TRUE(running.findRecoverable().empty()); // 自分の作業も含めない
}

TEST(AutosaveStoreTest, WorkLeftWithoutALockIsRecoverableNewestFirst)
{
    const QTemporaryDir root;
    const QDir folder(root.path());
    const QString older = leaveCrashedSession(folder, QStringLiteral("older"));
    const QString newer = leaveCrashedSession(folder,
                                              QStringLiteral("newer"),
                                              R"({"projectPath":"C:/work/ロボット.3dppa"})");
    const QDateTime now = QDateTime::currentDateTime();
    QFile older_file(older);
    ASSERT_TRUE(older_file.open(QIODevice::ReadWrite));
    ASSERT_TRUE(older_file.setFileTime(now.addSecs(-60), QFileDevice::FileModificationTime));
    older_file.close();

    AutosaveStore store(folder.path());
    ASSERT_TRUE(store.begin());
    const std::vector<RecoverableWork> works = store.findRecoverable();
    ASSERT_EQ(works.size(), 2U);
    EXPECT_EQ(works.at(0).projectFile, newer);
    EXPECT_EQ(works.at(0).originalProjectPath, QStringLiteral("C:/work/ロボット.3dppa"));
    EXPECT_EQ(works.at(1).projectFile, older);
    EXPECT_TRUE(works.at(1).originalProjectPath.isEmpty()); // まだ保存していなかった
    EXPECT_GT(works.at(0).savedAt, works.at(1).savedAt);

    AutosaveStore::remove(works.at(0));
    EXPECT_FALSE(QFile::exists(newer));
    EXPECT_FALSE(QFile::exists(folder.filePath(QStringLiteral("session-newer.json"))));
    EXPECT_EQ(store.findRecoverable().size(), 1U);
}

TEST(AutosaveStoreTest, DiscardKeepsTheLock)
{
    const QTemporaryDir root;
    const QDir folder(root.path());
    AutosaveStore store(folder.path());
    ASSERT_TRUE(store.begin());
    ASSERT_TRUE(writeFile(store.projectFile(), "zip"));
    ASSERT_TRUE(store.recordProject({}));
    store.discard();                      // 手で保存した
    EXPECT_EQ(filesIn(folder).size(), 1); // .lock だけ
    EXPECT_TRUE(store.isActive());
    ASSERT_TRUE(writeFile(store.projectFile(), "zip")); // また自動保存できる
}

TEST(AutosaveStoreTest, EndingWithoutEndKeepsTheWorkForRecovery)
{
    // 普通の終了（end）を経ずに終わった：ロックは外れるが、作業は次の起動で復元できる
    const QTemporaryDir root;
    QString project;
    {
        AutosaveStore store(root.path());
        ASSERT_TRUE(store.begin());
        project = store.projectFile();
        ASSERT_TRUE(writeFile(project, "zip"));
    }
    AutosaveStore next(root.path());
    ASSERT_TRUE(next.begin());
    const std::vector<RecoverableWork> works = next.findRecoverable();
    ASSERT_EQ(works.size(), 1U);
    EXPECT_EQ(works.at(0).projectFile, project);
}

TEST(AutosaveStoreTest, BeginRemovesLeftoversThatCannotBeRecovered)
{
    // 最初の自動保存を書き終える前に終わったセッションの、一時ファイルと記録
    const QTemporaryDir root;
    const QDir folder(root.path());
    ASSERT_TRUE(writeFile(folder.filePath(QStringLiteral("session-gone.3dppa.tmp")), "zip"));
    ASSERT_TRUE(writeFile(folder.filePath(QStringLiteral("session-gone.json")), "{}"));
    const QString kept = leaveCrashedSession(folder, QStringLiteral("kept"), "{}");
    ASSERT_TRUE(writeFile(folder.filePath(QStringLiteral("other.txt")), "not ours"));

    AutosaveStore store(folder.path());
    ASSERT_TRUE(store.begin());
    const QStringList files = filesIn(folder);
    EXPECT_FALSE(files.contains(QStringLiteral("session-gone.3dppa.tmp")));
    EXPECT_FALSE(files.contains(QStringLiteral("session-gone.json")));
    EXPECT_TRUE(files.contains(QStringLiteral("session-kept.3dppa")));
    EXPECT_TRUE(files.contains(QStringLiteral("session-kept.json"))); // 復元できる作業の記録は残す
    EXPECT_TRUE(files.contains(QStringLiteral("other.txt")));
    EXPECT_EQ(store.findRecoverable().size(), 1U);
}

TEST(AutosaveStoreTest, CannotBeginInAFolderThatCannotBeCreated)
{
    const QTemporaryDir root;
    const QString file = root.filePath(QStringLiteral("file"));
    ASSERT_TRUE(writeFile(file, "x"));
    AutosaveStore store(file + QStringLiteral("/autosave")); // ファイルの下にはフォルダを作れない
    EXPECT_FALSE(store.begin());
    EXPECT_FALSE(store.isActive());
    EXPECT_TRUE(store.projectFile().isEmpty());
}
