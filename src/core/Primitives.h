#pragma once

// 組み込みの形（#34）。モデルを読み込む前の表示と、描画のテストに使う。
//   タンジェントも計算しておく（core::computeTangents。高さから作る法線に使う。ADR-074）

#include "core/Mesh.h"

namespace ppa3d::core {

/// 原点を中心にした一辺 1 の立方体。面ごとに別のマテリアル（基本色）を持つ
///   （+X 赤、−X 水色、+Y 緑、−Y 紫、+Z 青、−Z 黄）。法線は面に垂直、UV は面ごとに 0〜1
[[nodiscard]] Model makeCubeModel();

/// 原点を中心にした直径 1 の球（#106）。白いマテリアル 1 つ。経線 kSphereSegments 本・緯線で kSphereRings 段に分ける。
///   法線は中心から外向き。UV は経度・緯度（u は +Z から +X の側へ 0〜1、v は上の極が 0・下の極が 1。
///   u = 0 と 1 の継ぎ目は頂点を分ける）。PBR の見え方（ハイライトの大きさなど）のテストに使う
inline constexpr unsigned kSphereSegments = 64;
inline constexpr unsigned kSphereRings = 32;
[[nodiscard]] Model makeSphereModel();

} // namespace ppa3d::core
