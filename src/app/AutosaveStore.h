#pragma once

// 自動保存のファイルと、異常終了の見分け（#99、ADR-060）
//   exe の隣の autosave/ に、起動ごとのセッション（ID）で次のファイルを置く（N-01）。
//     session-<ID>.3dppa  自動保存した作業（プロジェクトファイルと同じ形式）
//     session-<ID>.json   元のプロジェクトのパス（まだ保存していなければ空）
//     session-<ID>.lock   起動している間だけ持つロック（QLockFile）
//   普通に終了すると 3 つとも消す。ロックを誰も持っていない .3dppa が残っていれば、異常終了した作業として復元できる

#include <QDateTime>
#include <QString>

#include <memory>
#include <vector>

class QLockFile;

namespace ppa3d::app {

/// 異常終了したセッションが残した、復元できる作業
struct RecoverableWork
{
    /// 自動保存したプロジェクトファイル（session-<ID>.3dppa）
    QString projectFile;
    /// 元のプロジェクトのパス（まだ保存していなかった・記録が無ければ空）
    QString originalProjectPath;
    /// 自動保存した時刻
    QDateTime savedAt;
};

class AutosaveStore
{
public:
    /// folder（exe の隣の autosave/）を使う。begin を呼ぶまでファイルは作らない
    explicit AutosaveStore(QString folder);
    /// ロックだけを外す。自動保存は残すので、普通の終了（end）を経ずに終わったときは、次の起動で復元できる
    ~AutosaveStore();

    AutosaveStore(const AutosaveStore&) = delete;
    AutosaveStore& operator=(const AutosaveStore&) = delete;
    AutosaveStore(AutosaveStore&&) = delete;
    AutosaveStore& operator=(AutosaveStore&&) = delete;

    /// フォルダを作り、このセッションのロックを取る。できなければ false（自動保存はしない）
    bool begin();
    /// begin が成功して、end していない
    [[nodiscard]] bool isActive() const noexcept;
    /// このセッションの自動保存の書き先（begin の前は空）
    [[nodiscard]] QString projectFile() const;
    /// 自動保存を書き終えたら、元のプロジェクトのパスを記録する（空なら、まだ保存していない）
    bool recordProject(const QString& original_project_path);
    /// このセッションの自動保存を消す（手で保存した・保存済みの状態に戻った）。ロックは残す
    void discard() const;
    /// discard してロックを外す（普通に終了する）
    void end();

    /// ほかのセッションが残した、復元できる作業（新しい順）。起動しているセッションの作業は含めない
    [[nodiscard]] std::vector<RecoverableWork> findRecoverable() const;
    /// work のファイル（自動保存・記録・書きかけの一時ファイル）を消す
    static void remove(const RecoverableWork& work);

private:
    /// このセッションのファイルの名前（拡張子なし）
    [[nodiscard]] QString sessionBase() const;
    /// ほかのセッションが残した、復元できない一時ファイルと記録を消す
    void removeLeftovers() const;

    QString m_folder;
    QString m_id;
    std::unique_ptr<QLockFile> m_lock;
};

} // namespace ppa3d::app
