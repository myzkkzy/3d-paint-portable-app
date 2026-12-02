#pragma once

#include <string_view>

namespace ppa3d::core {

/// アプリケーションの表示名（ウィンドウのタイトル・About・ログ・Vulkan のアプリ名）
/// ファイル名（exe・配布物・ログファイル）は短い 3DPPA を使う（ADR-018）
inline constexpr std::string_view kAppName = "3D Paint Portable App";

/// バージョン文字列（SemVer。例："0.1.0"、"1.0.0-rc.1"）
/// CMake の PROJECT_VERSION に PPA3D_VERSION_SUFFIX を付けたもの（ADR-015）
[[nodiscard]] std::string_view versionString() noexcept;

} // namespace ppa3d::core
