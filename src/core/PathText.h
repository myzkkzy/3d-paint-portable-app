#pragma once

#include <filesystem>
#include <string>

namespace ppa3d::core {

/// パスを UTF-8 の文字列にする（ログ・エラーの詳細・ライブラリに渡すパス）。
/// path::string() は Windows の言語ごとの文字コードに直し、表せない文字があると例外を投げるので使わない
/// （英語の Windows で日本語のフォルダに置くと、起動できなくなる。#88）
[[nodiscard]] std::string toUtf8(const std::filesystem::path& path);

} // namespace ppa3d::core
