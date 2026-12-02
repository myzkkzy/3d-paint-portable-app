#pragma once

// 描画テストの画像（RGBA8）の読み書きと比較（#28、ADR-021）。GPU を使わない

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ppa3d::test {

/// RGBA8 の画像。1 画素 4 バイト、上の行から並ぶ。色は sRGB で符号化された値
struct Image
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba;

    [[nodiscard]] std::size_t pixelCount() const noexcept
    {
        return static_cast<std::size_t>(width) * height;
    }
};

/// PNG を RGBA8 で読む。無い・読めないときは nullopt
[[nodiscard]] std::optional<Image> loadPng(const std::filesystem::path& path);

/// PNG で書く。フォルダが無ければ作る。失敗したら false
[[nodiscard]] bool savePng(const std::filesystem::path& path, const Image& image);

/// 比べるときの許容誤差。GPU によって、三角形の縁のラスタライズや色の補間がわずかに違う
struct ImageTolerance
{
    /// 1 チャンネルの差がこれ以下なら、同じ色とみなす（0〜255）
    int channel = 0;
    /// 違う画素が全体のこの割合以下なら、一致とみなす（0〜1）
    double mismatchRatio = 0.0;
};

/// 比べた結果
struct ImageComparison
{
    /// 大きさが同じで、違う画素が許容の範囲内
    bool matches = false;
    bool sizeMatches = false;
    /// すべての画素のうち、1 チャンネルの差の最大（0〜255）
    int maxChannelDiff = 0;
    /// 1 チャンネルの差が tolerance.channel を超えた画素の数
    std::size_t mismatchedPixels = 0;
    std::size_t totalPixels = 0;
    /// 差分画像。違う画素は赤、同じ画素は期待の画像を暗くした灰色（大きさが違うときは空）
    Image diff;

    /// 失敗時の表示用の説明（英語）
    [[nodiscard]] std::string summary() const;
};

[[nodiscard]] ImageComparison compareImages(const Image& expected,
                                            const Image& actual,
                                            const ImageTolerance& tolerance);

} // namespace ppa3d::test
