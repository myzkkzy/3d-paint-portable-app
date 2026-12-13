#pragma once

// 最近使ったファイルと、ドロップで開くファイル（#100、F-47、ADR-061）
//   一覧は settings.ini の [recentFiles] に配列で持つ（1\path=...、size=N。新しい順）。
//   パスは絶対パス（区切りは /）。Windows なので、大文字と小文字の違いは同じファイルとみなす

#include <QString>
#include <QStringList>

class QMimeData;
class QSettings;

namespace ppa3d::app {

/// 一覧に残す数
inline constexpr int kMaxRecentFiles = 10;

/// 最近使ったファイル（新しい順）。手で書き換えた settings.ini でも、空・重複を除いて kMaxRecentFiles までにする
[[nodiscard]] QStringList recentFiles(QSettings& settings);
/// path を一覧の先頭に入れる（あれば先頭に移す）
void addRecentFile(QSettings& settings, const QString& path);
/// path を一覧から外す。一覧にあれば true
bool removeRecentFile(QSettings& settings, const QString& path);
/// 無いファイルを一覧から外す。外したものがあれば true
bool removeMissingRecentFiles(QSettings& settings);
/// 一覧を空にする
void clearRecentFiles(QSettings& settings);

/// 開けるファイルか（拡張子で決める：プロジェクト .3dppa と、io::AssimpImporter が読むモデル）
[[nodiscard]] bool isOpenableFile(const QString& path);
/// ドロップされたものが、開けるローカルのファイル 1 つだけならそのパス。そうでなければ空
[[nodiscard]] QString droppedOpenableFile(const QMimeData& data);

} // namespace ppa3d::app
