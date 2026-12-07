#pragma once

// PNG（8bit）の書き出し（#86、ADR-048）。GPU も Qt も使わないので、別のスレッドから呼べる

#include "core/Image.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace ppa3d::io {

/// 書き出しに失敗した理由（利用者向けの文言は app で作る。ADR-011）
enum class ExportErrorCode : std::uint8_t {
    None,
    /// 画像の大きさと中身が合わない・空
    InvalidImage,
    /// PNG に圧縮できない（メモリ不足など）
    EncodeFailed,
    /// ファイルを作れない（フォルダが無い・書き込みを許されていないなど）
    CreateFailed,
    /// 書いている途中で失敗した（ディスクの空きが無いなど）
    WriteFailed,
    /// 今あるファイルを置き換えられない（読み取り専用・ほかのアプリが使っているなど）
    ReplaceFailed,
};

struct ExportError
{
    ExportErrorCode code = ExportErrorCode::None;
    /// ログ用の説明（英語）
    std::string detail;

    [[nodiscard]] bool ok() const noexcept { return code == ExportErrorCode::None; }
};

/// image を RGBA 8bit の PNG で path に書く。色は sRGB であることをファイルに記録する（sRGB チャンク）。
/// 隣の一時ファイル（path に .tmp を付けた名前）に書き終えてから置き換えるので、失敗しても今あるファイルは残る。
/// フォルダは作らない。例外は投げない
[[nodiscard]] ExportError writePng(const std::filesystem::path& path,
                                   const core::ImageRgba8& image) noexcept;

} // namespace ppa3d::io
