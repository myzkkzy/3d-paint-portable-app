#include "core/StrokeTiles.h"

#include "core/Brush.h"
#include "core/Mesh.h"

#include <glm/common.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ppa3d::core {

namespace {

/// これより w が小さい頂点は、カメラの後ろ（か、すぐ前）とみなす
constexpr float kMinClipW = 1.0e-6F;
/// UV の三角形を囲む四角に足す余裕（テクセル）。ラスタライズの丸めで、四角の縁のテクセルを塗ることがある
constexpr float kUvMarginTexels = 1.0F;

/// 投影した NDC（−1〜1）を画面の位置（0〜1）にする係数
constexpr float kHalf = 0.5F;

/// 印の数の累積。at(cell) は升 [0, cell.x) × [0, cell.y) の印の数
class CoverageSums
{
public:
    explicit CoverageSums(const ScreenCoverage& coverage)
        : m_cells(coverage.cells())
        , m_sums(static_cast<std::size_t>(m_cells.x + 1) * (m_cells.y + 1), 0U)
    {
        for (std::uint32_t row = 0; row < m_cells.y; ++row) {
            for (std::uint32_t column = 0; column < m_cells.x; ++column) {
                const glm::uvec2 cell(column, row);
                const std::uint32_t mark = coverage.marked(cell) ? 1U : 0U;
                at(cell + 1U) = mark + at({column, row + 1}) + at({column + 1, row}) - at(cell);
            }
        }
    }

    /// 画面の四角 [min, max]（物理ピクセル）に掛かる升に、印があるか
    [[nodiscard]] bool any(const glm::vec2& min, const glm::vec2& max) const
    {
        const glm::vec2 extent = glm::vec2(m_cells) * static_cast<float>(ScreenCoverage::kCellSize);
        if (max.x < 0.0F || max.y < 0.0F || min.x >= extent.x || min.y >= extent.y) {
            return false; // 画面の外
        }
        const glm::uvec2 first = cellOf(min);
        const glm::uvec2 last = cellOf(max) + 1U;
        return at(last) + at(first) > at({first.x, last.y}) + at({last.x, first.y});
    }

private:
    /// 画面の位置が入る升（画面の外は端の升）
    [[nodiscard]] glm::uvec2 cellOf(const glm::vec2& pixel) const
    {
        const glm::vec2 index = glm::floor(pixel / static_cast<float>(ScreenCoverage::kCellSize));
        const glm::uvec2 cell(glm::clamp(index, glm::vec2(0.0F), glm::vec2(m_cells - 1U)));
        return cell;
    }
    [[nodiscard]] std::uint32_t at(glm::uvec2 cell) const
    {
        return m_sums.at((static_cast<std::size_t>(cell.y) * (m_cells.x + 1)) + cell.x);
    }
    std::uint32_t& at(glm::uvec2 cell)
    {
        return m_sums.at((static_cast<std::size_t>(cell.y) * (m_cells.x + 1)) + cell.x);
    }

    glm::uvec2 m_cells;
    std::vector<std::uint32_t> m_sums;
};

/// 頂点を画面に投影した位置（物理ピクセル）。カメラの後ろなら behind
struct ScreenVertex
{
    glm::vec2 pixel{0.0F};
    bool behind = false;
};

std::vector<ScreenVertex> projectVertices(const Mesh& mesh,
                                          const glm::mat4& view_projection,
                                          glm::uvec2 extent)
{
    const glm::vec2 size(extent);
    std::vector<ScreenVertex> vertices(mesh.positions.size());
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const glm::vec4 clip = view_projection * glm::vec4(mesh.positions.at(i), 1.0F);
        if (!(clip.w > kMinClipW)) { // NaN も後ろとみなす
            vertices.at(i).behind = true;
            continue;
        }
        // shaders/paint.frag と同じ式（NDC の y は下向き）
        const glm::vec2 ndc = glm::vec2(clip) / clip.w;
        vertices.at(i).pixel = ((ndc * kHalf) + kHalf) * size;
        vertices.at(i).behind = !std::isfinite(vertices.at(i).pixel.x)
                                || !std::isfinite(vertices.at(i).pixel.y);
    }
    return vertices;
}

/// タイルに分けたテクスチャ
struct TileGrid
{
    std::uint32_t textureSize = 0;
    std::uint32_t tileSize = 0;
    std::uint32_t perSide = 0;

    /// テクセルの位置を、テクスチャに収めたタイルの位置（横・縦の番号）にする
    [[nodiscard]] glm::uvec2 tileOf(const glm::vec2& texel) const
    {
        const glm::vec2 clamped = glm::clamp(glm::floor(texel),
                                             glm::vec2(0.0F),
                                             glm::vec2(static_cast<float>(textureSize - 1)));
        return glm::uvec2(clamped) / tileSize;
    }
};

/// 三角形の 3 つの頂点の番号
using Corners = std::array<std::uint32_t, 3>;

/// 三角形が、画面で印の付いた升に掛かるか（カメラの後ろにまたがるなら、分からないので掛かるとみなす）
bool touchesCoverage(const Corners& corners,
                     const std::vector<ScreenVertex>& vertices,
                     const CoverageSums& sums)
{
    if (std::ranges::any_of(corners,
                            [&](std::uint32_t vertex) { return vertices.at(vertex).behind; })) {
        return true;
    }
    glm::vec2 min = vertices.at(corners.at(0)).pixel;
    glm::vec2 max = min;
    for (const std::uint32_t vertex : corners) {
        min = glm::min(min, vertices.at(vertex).pixel);
        max = glm::max(max, vertices.at(vertex).pixel);
    }
    return sums.any(min, max);
}

/// 三角形の UV を囲む四角（＋余裕）が掛かるタイルに印を付ける。テクスチャの外（UV が 0〜1 の外）は塗られない
void markUvTiles(const Corners& corners,
                 const std::vector<glm::vec2>& uvs,
                 const TileGrid& grid,
                 std::vector<std::uint8_t>& touched)
{
    glm::vec2 uv_min = uvs.at(corners.at(0));
    glm::vec2 uv_max = uv_min;
    for (const std::uint32_t vertex : corners) {
        uv_min = glm::min(uv_min, uvs.at(vertex));
        uv_max = glm::max(uv_max, uvs.at(vertex));
    }
    const auto size = static_cast<float>(grid.textureSize);
    const glm::vec2 texel_min = (uv_min * size) - kUvMarginTexels;
    const glm::vec2 texel_max = (uv_max * size) + kUvMarginTexels;
    const bool inside = texel_max.x >= 0.0F && texel_max.y >= 0.0F && texel_min.x < size
                        && texel_min.y < size;
    if (!inside) { // NaN も外とみなす
        return;
    }
    const glm::uvec2 first = grid.tileOf(texel_min);
    const glm::uvec2 last = grid.tileOf(texel_max);
    for (std::uint32_t row = first.y; row <= last.y; ++row) {
        for (std::uint32_t column = first.x; column <= last.x; ++column) {
            touched.at((static_cast<std::size_t>(row) * grid.perSide) + column) = 1;
        }
    }
}
} // namespace

std::uint32_t tilesPerSide(std::uint32_t texture_size, std::uint32_t tile_size) noexcept
{
    return tile_size == 0 ? 0 : (texture_size + tile_size - 1) / tile_size;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): 番号・テクスチャ・タイルの順は tilesPerSide と同じ
TileRect tileRect(std::uint32_t tile, std::uint32_t texture_size, std::uint32_t tile_size) noexcept
{
    const std::uint32_t per_side = tilesPerSide(texture_size, tile_size);
    if (per_side == 0) {
        return TileRect{};
    }
    const std::uint32_t left = (tile % per_side) * tile_size;
    const std::uint32_t top = (tile / per_side) * tile_size;
    if (left >= texture_size || top >= texture_size) {
        return TileRect{};
    }
    return TileRect{.x = left,
                    .y = top,
                    .width = std::min(tile_size, texture_size - left),
                    .height = std::min(tile_size, texture_size - top)};
}

ScreenCoverage::ScreenCoverage(glm::uvec2 extent)
    : m_extent(extent)
    , m_cells((extent + kCellSize - 1U) / kCellSize)
    , m_flags(static_cast<std::size_t>(m_cells.x) * m_cells.y, 0U)
{}

void ScreenCoverage::add(std::span<const BrushStamp> stamps)
{
    if (m_cells.x == 0 || m_cells.y == 0) {
        return;
    }
    const glm::vec2 size(m_extent);
    for (const BrushStamp& stamp : stamps) {
        // stampBounds と同じく、縁に 1 ピクセルの余裕を足す
        const float reach = std::max(stamp.radius, 0.0F) + 1.0F;
        const glm::vec2 min = glm::max(stamp.center - reach, glm::vec2(0.0F));
        const glm::vec2 max = glm::min(stamp.center + reach, size - 1.0F);
        if (!(min.x <= max.x) || !(min.y <= max.y)) {
            continue; // 画面の外（NaN も含む）
        }
        const glm::uvec2 first = glm::uvec2(min) / kCellSize;
        const glm::uvec2 last = glm::uvec2(max) / kCellSize;
        for (std::uint32_t row = first.y; row <= last.y && row < m_cells.y; ++row) {
            for (std::uint32_t column = first.x; column <= last.x && column < m_cells.x; ++column) {
                std::uint8_t& flag = m_flags.at((static_cast<std::size_t>(row) * m_cells.x)
                                                + column);
                if (flag == 0) {
                    flag = 1;
                    ++m_marked;
                }
            }
        }
    }
}

bool ScreenCoverage::marked(glm::uvec2 cell) const noexcept
{
    if (cell.x >= m_cells.x || cell.y >= m_cells.y) {
        return false;
    }
    return m_flags.at((static_cast<std::size_t>(cell.y) * m_cells.x) + cell.x) != 0;
}

std::vector<std::uint32_t> strokeTiles(const Mesh& mesh,
                                       std::uint32_t material,
                                       const glm::mat4& view_projection,
                                       const ScreenCoverage& coverage,
                                       std::uint32_t texture_size,
                                       std::uint32_t tile_size)
{
    const std::uint32_t per_side = tilesPerSide(texture_size, tile_size);
    if (coverage.empty() || !mesh.hasUvs() || per_side == 0
        || mesh.uvs.size() != mesh.positions.size()) {
        return {};
    }
    const CoverageSums sums(coverage);
    const std::vector<ScreenVertex> vertices = projectVertices(mesh,
                                                               view_projection,
                                                               coverage.extent());
    const TileGrid grid{.textureSize = texture_size, .tileSize = tile_size, .perSide = per_side};
    std::vector<std::uint8_t> touched(static_cast<std::size_t>(per_side) * per_side, 0U);

    for (const Submesh& submesh : mesh.submeshes) {
        if (submesh.materialIndex != material) {
            continue;
        }
        const std::size_t end = std::min<std::size_t>(submesh.firstIndex + submesh.indexCount,
                                                      mesh.indices.size());
        for (std::size_t i = submesh.firstIndex; i + 2 < end; i += 3) {
            const Corners corners{mesh.indices.at(i),
                                  mesh.indices.at(i + 1),
                                  mesh.indices.at(i + 2)};
            const bool valid = std::ranges::none_of(corners, [&](std::uint32_t vertex) {
                return vertex >= vertices.size();
            });
            if (valid && touchesCoverage(corners, vertices, sums)) {
                markUvTiles(corners, mesh.uvs, grid, touched);
            }
        }
    }
    std::vector<std::uint32_t> tiles;
    for (std::size_t tile = 0; tile < touched.size(); ++tile) {
        if (touched.at(tile) != 0) {
            tiles.push_back(static_cast<std::uint32_t>(tile));
        }
    }
    return tiles;
}

} // namespace ppa3d::core
