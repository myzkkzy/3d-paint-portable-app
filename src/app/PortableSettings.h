#pragma once

#include <QSettings>

#include <memory>

namespace p3d::app {

/// 実行ファイルと同じフォルダの settings.ini を使う QSettings を作る。
/// レジストリやユーザープロファイルには書き込まない（ポータブル動作のため）。
[[nodiscard]] std::unique_ptr<QSettings> createPortableSettings();

/// ログファイルのパス（実行ファイルと同じフォルダの logs/paint3d.log。ADR-016）
[[nodiscard]] QString portableLogFilePath();

} // namespace p3d::app
