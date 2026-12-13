#include "app/AutosaveStore.h"

#include "core/Log.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QStringList>
#include <QUuid>

#include <algorithm>
#include <memory>
#include <utility>

namespace ppa3d::app {

namespace {

constexpr const char* kLogCategory = "app";
/// セッションのファイルの名前の始まり
constexpr const char* kSessionPrefix = "session-";
/// 記録の JSON のキー
constexpr const char* kProjectPathKey = "projectPath";

QString withSuffix(const QString& base, const char* suffix)
{
    return base + QString::fromLatin1(suffix);
}

/// セッションのファイル（.3dppa・.3dppa.tmp・.json）から、そのセッションのファイルの名前（拡張子なし）
QString baseOf(const QString& path)
{
    for (const QString& suffix :
         {QStringLiteral(".3dppa.tmp"), QStringLiteral(".3dppa"), QStringLiteral(".json")}) {
        if (path.endsWith(suffix)) {
            return path.left(path.size() - suffix.size());
        }
    }
    return path;
}

std::string native(const QString& path)
{
    return QDir::toNativeSeparators(path).toStdString();
}

/// 記録から元のプロジェクトのパスを読む（無い・読めなければ空）
QString readOriginalProject(const QString& info_path)
{
    QFile file(info_path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QJsonDocument json = QJsonDocument::fromJson(file.readAll());
    return json.object().value(QString::fromLatin1(kProjectPathKey)).toString();
}

/// path のロックを持っているセッションが起動しているか
bool isLockHeld(const QString& lock_path)
{
    QLockFile lock(lock_path);
    lock.setStaleLockTime(0); // 時間では古いとみなさない（プロセスが無いときだけ）
    if (lock.tryLock(0)) {
        lock.unlock(); // 異常終了したセッションのロック（または無い）。取ったロックは外して消す
        return false;
    }
    return lock.error() == QLockFile::LockFailedError;
}

} // namespace

AutosaveStore::AutosaveStore(QString folder)
    : m_folder(std::move(folder))
{}

AutosaveStore::~AutosaveStore() = default; // QLockFile がロックを外して消す

bool AutosaveStore::begin()
{
    if (isActive()) {
        return true;
    }
    if (!QDir().mkpath(m_folder)) {
        core::log::warning(kLogCategory,
                           "Cannot create the autosave folder {}; autosave is off",
                           native(m_folder));
        return false;
    }
    m_id = QUuid::createUuid().toString(QUuid::Id128);
    auto lock = std::make_unique<QLockFile>(withSuffix(sessionBase(), ".lock"));
    lock->setStaleLockTime(0); // ほかのセッションに、時間で古いとみなされないように
    if (!lock->tryLock(0)) {
        core::log::warning(kLogCategory,
                           "Cannot lock the autosave session in {}; autosave is off",
                           native(m_folder));
        m_id.clear();
        return false;
    }
    m_lock = std::move(lock);
    core::log::info(kLogCategory, "Autosave session {} in {}", m_id.toStdString(), native(m_folder));
    removeLeftovers();
    return true;
}

void AutosaveStore::removeLeftovers() const
{
    // 最初の自動保存を書き終える前に異常終了したセッションの、一時ファイルと記録（復元できるものは無い）
    const QDir folder(m_folder);
    const QStringList names = folder.entryList({QString::fromLatin1(kSessionPrefix) + "*.tmp",
                                                QString::fromLatin1(kSessionPrefix) + "*.json"},
                                               QDir::Files);
    for (const QString& name : names) {
        const QString path = folder.filePath(name);
        const QString base = baseOf(path);
        if (base == sessionBase() || QFile::exists(withSuffix(base, ".3dppa"))
            || isLockHeld(withSuffix(base, ".lock"))) {
            continue; // このセッション、復元できる作業、起動しているセッションのもの
        }
        if (!QFile::remove(path)) {
            core::log::warning(kLogCategory, "Cannot delete {}", native(path));
        }
    }
}

bool AutosaveStore::isActive() const noexcept
{
    return m_lock != nullptr;
}

QString AutosaveStore::projectFile() const
{
    return isActive() ? withSuffix(sessionBase(), ".3dppa") : QString();
}

bool AutosaveStore::recordProject(const QString& original_project_path)
{
    if (!isActive()) {
        return false;
    }
    QJsonObject object;
    object.insert(QString::fromLatin1(kProjectPathKey), original_project_path);
    QFile file(withSuffix(sessionBase(), ".json"));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        || file.write(QJsonDocument(object).toJson()) < 0) {
        core::log::warning(kLogCategory, "Cannot write {}", native(file.fileName()));
        return false;
    }
    return true;
}

void AutosaveStore::discard() const
{
    if (!isActive()) {
        return;
    }
    remove(RecoverableWork{.projectFile = projectFile(), .originalProjectPath = {}, .savedAt = {}});
}

void AutosaveStore::end()
{
    if (!isActive()) {
        return;
    }
    discard();
    m_lock->unlock(); // ロックのファイルも消える
    m_lock.reset();
    m_id.clear();
}

std::vector<RecoverableWork> AutosaveStore::findRecoverable() const
{
    std::vector<RecoverableWork> works;
    const QDir folder(m_folder);
    const QStringList names = folder.entryList({QString::fromLatin1(kSessionPrefix) + "*.3dppa"},
                                               QDir::Files);
    for (const QString& name : names) {
        const QString project_file = folder.filePath(name);
        if (project_file == projectFile()) {
            continue;
        }
        const QString base = baseOf(project_file);
        if (isLockHeld(withSuffix(base, ".lock"))) {
            continue; // 起動しているセッション
        }
        works.push_back(
            RecoverableWork{.projectFile = project_file,
                            .originalProjectPath = readOriginalProject(withSuffix(base, ".json")),
                            .savedAt = QFileInfo(project_file).lastModified()});
    }
    std::ranges::sort(works, [](const RecoverableWork& lhs, const RecoverableWork& rhs) {
        return lhs.savedAt > rhs.savedAt;
    });
    return works;
}

void AutosaveStore::remove(const RecoverableWork& work)
{
    const QString base = baseOf(work.projectFile);
    for (const QString& path :
         {work.projectFile, withSuffix(base, ".3dppa.tmp"), withSuffix(base, ".json")}) {
        if (QFile::exists(path) && !QFile::remove(path)) {
            core::log::warning(kLogCategory, "Cannot delete {}", native(path));
        }
    }
}

QString AutosaveStore::sessionBase() const
{
    return QDir(m_folder).filePath(QString::fromLatin1(kSessionPrefix) + m_id);
}

} // namespace ppa3d::app
