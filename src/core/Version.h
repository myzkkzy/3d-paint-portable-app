#pragma once

#include <string_view>

namespace p3d::core {

/// アプリケーション名
inline constexpr std::string_view kAppName = "Paint3D";

/// バージョン文字列（CMake の PROJECT_VERSION）
[[nodiscard]] std::string_view versionString() noexcept;

} // namespace p3d::core
