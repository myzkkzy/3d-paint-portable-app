#pragma once

// 環境光の HDRI（Radiance HDR、.hdr）を読む（#107、ADR-073）。GPU も Qt も使わない
//   画像は正距円筒（core::EnvironmentImage）として扱う。読めなければ app は一様な環境で照らす

#include "core/Lighting.h"

#include <filesystem>
#include <optional>

namespace ppa3d::io {

/// path の .hdr を読む。ファイルが無い・壊れている・大きすぎる（8K を超える）なら std::nullopt（理由はログに出す）
[[nodiscard]] std::optional<core::EnvironmentImage> readEnvironmentImage(
    const std::filesystem::path& path);

} // namespace ppa3d::io
