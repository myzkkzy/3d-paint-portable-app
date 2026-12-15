#include "core/UvCheck.h"

#include "core/Mesh.h"

#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace ppa3d::core {

namespace {

/// 格子を粗くするときの下限（1 辺のマスの数）
constexpr int kMinResolution = 16;

/// UV がこれより広い（1 枚の何倍か）三角形は、塗らずに重なりとして数える
constexpr double kMaxExtent = 256.0;

/// UV の面積（の 2 倍）がこれ以下の三角形は、つぶれているとみなす。
/// 16384 × 16384 のテクスチャの 1 画素（約 3.7e-9）よりずっと小さい
constexpr double kCollapsedArea = 1e-12;

/// マスを使う三角形がまだ無いことを表す
constexpr std::uint32_t kNoOwner = std::numeric_limits<std::uint32_t>::max();

/// サンプルの位置はマスの中心（i + 0.5）
constexpr double kHalf = 0.5;

/// UV の点（誤差を減らすため double で計算する）
struct Point
{
    double u = 0.0;
    double v = 0.0;
};

Point toPoint(const glm::vec2& tex_coord)
{
    return {.u = static_cast<double>(tex_coord.x), .v = static_cast<double>(tex_coord.y)};
}

bool precedes(const Point& lhs, const Point& rhs)
{
    return lhs.u < rhs.u || (lhs.u == rhs.u && lhs.v < rhs.v);
}

/// 点 sample が辺 start → end の左（v が上向きの座標で）にあれば正、右にあれば負、辺の上なら 0。
/// 同じ辺を逆向きにたどると、ちょうど符号だけが逆になるよう、端点の順をそろえて計算する
/// （隣の三角形と、共有する辺の上のマスの判定が食い違わないようにする）
double edgeValue(const Point& start, const Point& end, const Point& sample)
{
    if (precedes(end, start)) {
        return -edgeValue(end, start, sample);
    }
    return ((end.u - start.u) * (sample.v - start.v)) - ((end.v - start.v) * (sample.u - start.u));
}

/// 辺の上のサンプルを、この辺の三角形が使うか（左上の規則）。
/// 逆向きの辺では必ず逆の答えになるので、辺を共有する 2 つの三角形のどちらか一方だけが使う
bool ownsEdge(const Point& start, const Point& end)
{
    const double delta_u = end.u - start.u;
    const double delta_v = end.v - start.v;
    return delta_v < 0.0 || (delta_v == 0.0 && delta_u > 0.0);
}

/// 点 sample が辺 start → end の内側（左）にあるか。辺の上なら、左上の規則で決める
bool isInside(const Point& start, const Point& end, const Point& sample)
{
    const double value = edgeValue(start, end, sample);
    return value > 0.0 || (value == 0.0 && ownsEdge(start, end));
}

/// 三角形（向きは反時計回りにそろえたもの）
struct Triangle
{
    std::array<Point, 3> corners;

    [[nodiscard]] bool contains(const Point& sample) const
    {
        return isInside(corners.at(0), corners.at(1), sample)
               && isInside(corners.at(1), corners.at(2), sample)
               && isInside(corners.at(2), corners.at(0), sample);
    }
};

/// 三角形の UV の外接矩形の大きさ
struct Extent
{
    double width = 0.0;
    double height = 0.0;
};

Extent extentOf(const Triangle& triangle)
{
    const auto [min_u, max_u] = std::minmax(
        {triangle.corners.at(0).u, triangle.corners.at(1).u, triangle.corners.at(2).u});
    const auto [min_v, max_v] = std::minmax(
        {triangle.corners.at(0).v, triangle.corners.at(1).v, triangle.corners.at(2).v});
    return {.width = max_u - min_u, .height = max_v - min_v};
}

/// 三角形の分類
enum class Kind : std::uint8_t {
    Normal,    ///< 格子に塗って調べる
    Collapsed, ///< UV の面積が 0（または UV が数でない）
    TooWide,   ///< UV が広すぎる。塗らずに重なりとして数える
};

struct Classified
{
    Kind kind = Kind::Normal;
    Triangle triangle;
};

Classified classify(const Mesh& mesh, std::size_t index)
{
    const auto corner_of = [&](std::size_t corner) {
        return toPoint(mesh.uvs.at(mesh.indices.at((index * 3) + corner)));
    };
    Triangle triangle{.corners = {corner_of(0), corner_of(1), corner_of(2)}};
    for (const Point& corner : triangle.corners) {
        if (!std::isfinite(corner.u) || !std::isfinite(corner.v)) {
            return {.kind = Kind::Collapsed, .triangle = triangle};
        }
    }
    const double area = edgeValue(triangle.corners.at(0),
                                  triangle.corners.at(1),
                                  triangle.corners.at(2));
    if (std::abs(area) <= kCollapsedArea) {
        return {.kind = Kind::Collapsed, .triangle = triangle};
    }
    if (area < 0.0) {
        std::swap(triangle.corners.at(1), triangle.corners.at(2)); // 反時計回りにそろえる
    }
    const Extent extent = extentOf(triangle);
    if (extent.width > kMaxExtent || extent.height > kMaxExtent) {
        return {.kind = Kind::TooWide, .triangle = triangle};
    }
    return {.kind = Kind::Normal, .triangle = triangle};
}

/// 調べるマスの数が予算に収まるよう、格子の 1 辺のマスの数を決める（上限から半分ずつ減らす）。
/// 分類は軽いので、結果を溜めずに（大きなモデルでメモリを使わないよう）ここと checkUvs で 2 回行う
int chooseResolution(const Mesh& mesh, const UvCheckOptions& options)
{
    // 三角形ごとの外接矩形のマスの数は、おおよそ (幅 × N + 1) × (高さ × N + 1)
    double area_sum = 0.0;
    double side_sum = 0.0;
    double count = 0.0;
    for (std::size_t index = 0; index < mesh.triangleCount(); ++index) {
        const Classified item = classify(mesh, index);
        if (item.kind == Kind::Normal) {
            const Extent extent = extentOf(item.triangle);
            area_sum += extent.width * extent.height;
            side_sum += extent.width + extent.height;
            count += 1.0;
        }
    }
    const int lowest = std::min(kMinResolution, options.maxResolution);
    int resolution = std::max(options.maxResolution, 1);
    while (resolution > lowest) {
        const auto size = static_cast<double>(resolution);
        if ((area_sum * size * size) + (side_sum * size) + count <= options.sampleBudget) {
            break;
        }
        resolution /= 2;
    }
    return std::max(resolution, lowest);
}

/// UV の 1 枚を分けた格子。マスごとに、最初に使った三角形と、2 回以上使われたかを持つ。
/// テクスチャセット（マテリアル）ごとに使い直し、使ったマス・重なったマスの数を足していく
class UvGrid
{
public:
    UvGrid(int resolution, const Mesh& mesh)
        : m_resolution(resolution)
        , m_owners(static_cast<std::size_t>(resolution) * static_cast<std::size_t>(resolution),
                   kNoOwner)
        , m_shared(m_owners.size(), 0)
        , m_overlapping(mesh.triangleCount(), 0)
    {}

    /// 三角形 index が中心を含むマスを、繰り返しで折り返して使う
    void fill(const Triangle& triangle, std::uint32_t index)
    {
        const auto size = static_cast<double>(m_resolution);
        const auto [min_u, max_u] = std::minmax(
            {triangle.corners.at(0).u, triangle.corners.at(1).u, triangle.corners.at(2).u});
        const auto [min_v, max_v] = std::minmax(
            {triangle.corners.at(0).v, triangle.corners.at(1).v, triangle.corners.at(2).v});
        // 中心 (i + 0.5) / N が範囲に入るマスだけを調べる
        const auto first_column = static_cast<std::int64_t>(std::ceil((min_u * size) - kHalf));
        const auto last_column = static_cast<std::int64_t>(std::floor((max_u * size) - kHalf));
        const auto first_row = static_cast<std::int64_t>(std::ceil((min_v * size) - kHalf));
        const auto last_row = static_cast<std::int64_t>(std::floor((max_v * size) - kHalf));
        for (std::int64_t row = first_row; row <= last_row; ++row) {
            const double sample_v = (static_cast<double>(row) + kHalf) / size;
            for (std::int64_t column = first_column; column <= last_column; ++column) {
                const Point sample{.u = (static_cast<double>(column) + kHalf) / size, .v = sample_v};
                if (triangle.contains(sample)) {
                    use(cellOf(column, row), index);
                }
            }
        }
    }

    void markOverlapping(std::uint32_t index) { m_overlapping.at(index) = 1; }

    /// 1 つのテクスチャセットを調べ終えた。数を足し、次のテクスチャセットのために格子を空にする
    void finishTextureSet()
    {
        m_usedCells += static_cast<std::size_t>(
            std::ranges::count_if(m_owners, [](std::uint32_t owner) { return owner != kNoOwner; }));
        m_sharedCells += static_cast<std::size_t>(std::ranges::count(m_shared, 1));
        ++m_textureSets;
        std::ranges::fill(m_owners, kNoOwner);
        std::ranges::fill(m_shared, 0);
    }

    void report(UvReport& result) const
    {
        const auto cells = static_cast<double>(m_owners.size());
        result.overlappingTriangles = static_cast<std::size_t>(std::ranges::count(m_overlapping, 1));
        result.coverage = m_textureSets == 0 ? 0.0
                                             : static_cast<double>(m_usedCells)
                                                   / (cells * static_cast<double>(m_textureSets));
        result.overlapRatio = m_usedCells == 0 ? 0.0
                                               : static_cast<double>(m_sharedCells)
                                                     / static_cast<double>(m_usedCells);
        result.resolution = m_resolution;
    }

private:
    [[nodiscard]] std::size_t cellOf(std::int64_t column, std::int64_t row) const
    {
        const auto wrap = [this](std::int64_t value) {
            const std::int64_t size = m_resolution;
            return static_cast<std::size_t>(((value % size) + size) % size);
        };
        return (wrap(row) * static_cast<std::size_t>(m_resolution)) + wrap(column);
    }

    void use(std::size_t cell, std::uint32_t index)
    {
        std::uint32_t& owner = m_owners.at(cell);
        if (owner == kNoOwner) {
            owner = index;
            return;
        }
        // すでに使われている（自分自身の折り返しも含む）
        m_shared.at(cell) = 1;
        m_overlapping.at(owner) = 1;
        m_overlapping.at(index) = 1;
    }

    int m_resolution;
    std::vector<std::uint32_t> m_owners;
    std::vector<std::uint8_t> m_shared;
    std::vector<std::uint8_t> m_overlapping;
    std::size_t m_usedCells = 0;
    std::size_t m_sharedCells = 0;
    std::size_t m_textureSets = 0;
};

/// 三角形 index を分類し、格子に塗るか数える
void checkTriangle(const Mesh& mesh, std::size_t index, UvGrid& grid, UvReport& result)
{
    const auto triangle_id = static_cast<std::uint32_t>(index);
    const Classified item = classify(mesh, index);
    switch (item.kind) {
    case Kind::Normal:
        grid.fill(item.triangle, triangle_id);
        break;
    case Kind::Collapsed:
        ++result.collapsedTriangles;
        break;
    case Kind::TooWide:
        grid.markOverlapping(triangle_id);
        break;
    }
}

/// マテリアルの番号ごとに、その区分（Submesh）の三角形を調べる。区分が無ければ、全体を 1 つのマテリアルとみなす
void checkEachTextureSet(const Mesh& mesh, UvGrid& grid, UvReport& result)
{
    if (mesh.submeshes.empty()) {
        for (std::size_t index = 0; index < mesh.triangleCount(); ++index) {
            checkTriangle(mesh, index, grid, result);
        }
        grid.finishTextureSet();
        return;
    }
    std::vector<std::uint32_t> materials;
    materials.reserve(mesh.submeshes.size());
    for (const Submesh& submesh : mesh.submeshes) {
        materials.push_back(submesh.materialIndex);
    }
    std::ranges::sort(materials);
    const auto duplicates = std::ranges::unique(materials);
    materials.erase(duplicates.begin(), duplicates.end());
    for (const std::uint32_t material : materials) {
        for (const Submesh& submesh : mesh.submeshes) {
            if (submesh.materialIndex != material) {
                continue;
            }
            const std::size_t first = submesh.firstIndex / 3;
            const std::size_t last = first + (submesh.indexCount / 3);
            for (std::size_t index = first; index < last && index < mesh.triangleCount(); ++index) {
                checkTriangle(mesh, index, grid, result);
            }
        }
        grid.finishTextureSet();
    }
}

} // namespace

UvReport checkUvs(const Mesh& mesh, const UvCheckOptions& options)
{
    UvReport result;
    result.hasUvs = mesh.hasUvs();
    result.triangleCount = mesh.triangleCount();
    if (!result.hasUvs) {
        return result;
    }

    UvGrid grid(chooseResolution(mesh, options), mesh);
    checkEachTextureSet(mesh, grid, result);
    grid.report(result);
    return result;
}

} // namespace ppa3d::core
