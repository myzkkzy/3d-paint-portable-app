#pragma once

#include <string_view>

namespace p3d::core {

/// アプリケーション名
inline constexpr std::string_view kAppName = "Paint3D";

/// バージョン文字列（SemVer。例："0.1.0"、"1.0.0-rc.1"）
/// CMake の PROJECT_VERSION に P3D_VERSION_SUFFIX を付けたもの（ADR-015）
[[nodiscard]] std::string_view versionString() noexcept;

} // namespace p3d::core
