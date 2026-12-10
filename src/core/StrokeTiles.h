#pragma once

// ストロークで変わりうるテクスチャのタイル（#89、ADR-010、ADR-053）
//   Undo のために、塗り終わったときに、変わりうるタイルの前後の中身だけを残す。
//   GPU がどのテクセルを塗ったかは、待たずには分からない（ADR-005）ので、CPU で多めに求める。
//   1. スタンプの円が掛かった画面の範囲を、粗い升目（ScreenCoverage）に記録する
//   2. メッシュの三角形を画面に投影し、その範囲に掛かる三角形の UV が触れるタイルを集める
//   裏向きの面・手前の面に隠れた面も含むので、実際に塗った所より多くなるが、少なくはならない
//   （塗る処理 shaders/paint.frag は、この範囲の外を塗らない）。Qt・Vulkan に依存しない

#include "core/Brush.h"
#include "core/Mesh.h"

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace ppa3d::core {

/// Undo のタイルの 1 辺（テクセル）。テクスチャの解像度（256〜8K）はどれもこれの倍数
inline constexpr std::uint32_t kUndoTileSize = 128;

/// テクスチャの中の四角（テクセル。左上が原点）
struct TileRect
{
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    friend constexpr bool operator==(const TileRect&, const TileRect&) = default;
};

/// 1 辺 texture_size のテクスチャの、1 辺のタイルの数（端の半端なタイルも数える）
[[nodiscard]] std::uint32_t tilesPerSide(std::uint32_t texture_size,
                                         std::uint32_t tile_size = kUndoTileSize) noexcept;

/// tile 番目（左上から行ごと）のタイルの四角。端のタイルはテクスチャに収まるよう小さくする
[[nodiscard]] TileRect tileRect(std::uint32_t tile,
                                std::uint32_t texture_size,
                                std::uint32_t tile_size = kUndoTileSize) noexcept;

/// ストロークのスタンプが掛かった画面の範囲（物理ピクセル。左上が原点）を、粗い升目で持つ
class ScreenCoverage
{
public:
    /// 1 升の 1 辺（物理ピクセル）
    static constexpr std::uint32_t kCellSize = 16;

    ScreenCoverage() = default;
    /// 大きさ extent の画面。何も掛かっていない状態で始める
    explicit ScreenCoverage(glm::uvec2 extent);

    /// stamps の円を囲む四角が掛かる升に印を付ける（画面の外は切り捨てる）
    void add(std::span<const BrushStamp> stamps);

    [[nodiscard]] glm::uvec2 extent() const noexcept { return m_extent; }
    /// 印の付いた升が無いか
    [[nodiscard]] bool empty() const noexcept { return m_marked == 0; }
    /// 升の数（横・縦）
    [[nodiscard]] glm::uvec2 cells() const noexcept { return m_cells; }
    /// cell（横・縦の番号）の升に印が付いているか（範囲外は false）
    [[nodiscard]] bool marked(glm::uvec2 cell) const noexcept;

private:
    glm::uvec2 m_extent{0U};
    glm::uvec2 m_cells{0U};
    std::vector<std::uint8_t> m_flags;
    std::size_t m_marked = 0;
};

/// mesh の material のマテリアルの三角形のうち、view_projection で画面に投影して coverage の印に掛かるものの
/// UV が触れるタイルの番号（昇順・重複なし）。UV のテクスチャは 1 辺 texture_size。
/// カメラの後ろにまたがる三角形は、画面のどこに掛かるか分からないので、印が 1 つでもあれば含める
[[nodiscard]] std::vector<std::uint32_t> strokeTiles(const Mesh& mesh,
                                                     std::uint32_t material,
                                                     const glm::mat4& view_projection,
                                                     const ScreenCoverage& coverage,
                                                     std::uint32_t texture_size,
                                                     std::uint32_t tile_size = kUndoTileSize);

} // namespace ppa3d::core
