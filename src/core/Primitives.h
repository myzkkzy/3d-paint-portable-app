#pragma once

// 組み込みの形（#34）。モデルを読み込む前の表示と、描画のテストに使う

#include "core/Mesh.h"

namespace ppa3d::core {

/// 原点を中心にした一辺 1 の立方体。面ごとに別のマテリアル（基本色）を持つ
///   （+X 赤、−X 水色、+Y 緑、−Y 紫、+Z 青、−Z 黄）。法線は面に垂直、UV は面ごとに 0〜1
[[nodiscard]] Model makeCubeModel();

} // namespace ppa3d::core
