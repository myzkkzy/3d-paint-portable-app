#pragma once

// CPU 側の画像（#86、ADR-048）。GPU から読み戻したテクスチャを、ファイルの書き出し（io）に渡す

#include <cstdint>
#include <vector>

namespace ppa3d::core {

/// RGBA8 の画像。1 画素 4 バイト、上の行から隙間なく並ぶ。RGB は sRGB で符号化された値、A はリニア
struct ImageRgba8
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> pixels;
};

} // namespace ppa3d::core
