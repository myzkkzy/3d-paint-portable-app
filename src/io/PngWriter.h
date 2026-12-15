#pragma once

// PNG の書き出し。8bit は stb_image_write（#86、ADR-048）、16bit は libpng（#112、ADR-068）。GPU も Qt も使わないので、別のスレッドから呼べる

#include "core/Image.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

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

/// PNG にする画像（#96）。上の行から隙間なく並ぶ 8bit の値
struct PngSource
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    /// 1 画素の値の数。1（グレー）、2（グレーとアルファ）、4（RGBA）のどれか
    std::uint32_t components = 4;
    std::span<const std::uint8_t> pixels;
    /// 色が sRGB であることをファイルに記録する（sRGB チャンク）
    bool srgb = false;
};

/// source を PNG のバイト列にして out に入れる（ファイルには書かない）。例外は投げない
[[nodiscard]] ExportError encodePng(const PngSource& source,
                                    std::vector<std::uint8_t>& out) noexcept;

/// 16bit の PNG にする画像（#112）。上の行から隙間なく並ぶ 16bit の値（0〜65535）
struct PngSource16
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    /// 1 画素の値の数。1（グレー）、2（グレーとアルファ）、4（RGBA）のどれか
    std::uint32_t components = 4;
    std::span<const std::uint16_t> pixels;
    /// 色が sRGB であることをファイルに記録する（sRGB チャンク）。高さなど色でない値では付けない
    bool srgb = false;
};

/// source を 16bit の PNG のバイト列にして out に入れる（ファイルには書かない）。例外は投げない
[[nodiscard]] ExportError encodePng16(const PngSource16& source,
                                      std::vector<std::uint8_t>& out) noexcept;

/// image を RGBA 8bit の PNG で path に書く。色は sRGB であることをファイルに記録する（sRGB チャンク）。
/// 隣の一時ファイル（path に .tmp を付けた名前）に書き終えてから置き換えるので、失敗しても今あるファイルは残る。
/// フォルダは作らない。例外は投げない
[[nodiscard]] ExportError writePng(const std::filesystem::path& path,
                                   const core::ImageRgba8& image) noexcept;

} // namespace ppa3d::io
