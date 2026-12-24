#pragma once

// 画像の大きさを変える（#110、ADR-076）。モデルに付いているテクスチャを、ドキュメントの解像度に合わせるのに使う
//   縮小する向きは面積平均（画素の覆う割合で重み付け）、拡大する向きは線形補間、同じ大きさならそのまま。
//   値は vec4 で受け渡す。sRGB の色はリニアに直してから、法線は向きにしてから渡す（ADR-012）

#include <glm/vec4.hpp>

#include <cstdint>
#include <functional>
#include <span>

namespace ppa3d::core {

struct ImageSize
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

/// row_index 行目の画素を row（元の画像の幅）に書く
using ImageRowReader = std::function<void(std::uint32_t row_index, std::span<glm::vec4> row)>;
/// row_index 行目の結果 row（結果の画像の幅）を受け取る
using ImageRowWriter = std::function<void(std::uint32_t row_index, std::span<const glm::vec4> row)>;

/// source の大きさの画像を target の大きさにする。縦横の比が違えば、それぞれの向きに伸び縮みさせる。
/// 端の外は端の画素とみなす。どちらかの大きさが 0 なら何もしない。
/// 途中の結果は数行分しか持たない（8K の画像でも大きなメモリを使わない）
void resampleImage(ImageSize source,
                   ImageSize target,
                   const ImageRowReader& read_row,
                   const ImageRowWriter& write_row);

} // namespace ppa3d::core
