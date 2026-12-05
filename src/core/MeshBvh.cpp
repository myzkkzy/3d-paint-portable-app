#include "core/MeshBvh.h"

#include "core/Bounds.h"
#include "core/Mesh.h"
#include "core/Ray.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace ppa3d::core {

namespace {

/// 葉に入れる三角形の数の目安（これ以下なら分けない）
constexpr std::uint32_t kLeafSize = 4;
/// 分けても得にならないときに、葉にしてよい三角形の数の上限
constexpr std::uint32_t kMaxLeafSize = 16;
/// SAH を近似するビンの数
constexpr int kBinCount = 16;
/// たどるときのスタックの深さ（BVH の深さの上限）
constexpr std::size_t kStackSize = 64;
/// 面積 0 とみなす三角形の行列式
constexpr float kParallelEpsilon = 1e-12F;
/// 半分
constexpr float kHalf = 0.5F;

/// 空の箱（どの点を足しても広がる）
struct Box
{
    glm::vec3 min{std::numeric_limits<float>::max()};
    glm::vec3 max{std::numeric_limits<float>::lowest()};

    void grow(const glm::vec3& point) noexcept
    {
        min = glm::min(min, point);
        max = glm::max(max, point);
    }
    void grow(const Box& box) noexcept
    {
        min = glm::min(min, box.min);
        max = glm::max(max, box.max);
    }
    [[nodiscard]] bool isEmpty() const noexcept { return min.x > max.x; }
    /// 表面積の半分（SAH の比較には比だけが要る）
    [[nodiscard]] float halfArea() const noexcept
    {
        if (isEmpty()) {
            return 0.0F;
        }
        const glm::vec3 size = max - min;
        return (size.x * size.y) + (size.y * size.z) + (size.z * size.x);
    }
};

/// 三角形の作り途中の情報
struct BuildTriangle
{
    Box box;
    glm::vec3 centroid{0.0F};
    std::uint32_t index = 0;
};

/// 分け方
struct Split
{
    int axis = -1;
    /// このビンより後（> bin）を右に入れる
    int bin = 0;
    float cost = std::numeric_limits<float>::max();
};

/// ビン 1 つ分
struct Bin
{
    Box box;
    std::uint32_t count = 0;
};

/// centroid が軸 axis のどのビンに入るか
int binOf(const BuildTriangle& triangle, int axis, float min, float scale) noexcept
{
    const int bin = static_cast<int>((triangle.centroid[axis] - min) * scale);
    return std::clamp(bin, 0, kBinCount - 1);
}

/// [first, last) の三角形をいちばん安く分ける分け方（SAH をビンで近似）
Split findSplit(const std::vector<BuildTriangle>& triangles,
                std::size_t first,
                std::size_t last,
                const Box& centroids)
{
    Split best;
    for (int axis = 0; axis < 3; ++axis) {
        const float extent = centroids.max[axis] - centroids.min[axis];
        if (extent <= 0.0F) {
            continue; // この軸では中心がそろっていて分けられない
        }
        const float scale = static_cast<float>(kBinCount) / extent;
        std::array<Bin, kBinCount> bins{};
        for (std::size_t index = first; index < last; ++index) {
            Bin& bin = bins.at(static_cast<std::size_t>(
                binOf(triangles.at(index), axis, centroids.min[axis], scale)));
            bin.box.grow(triangles.at(index).box);
            ++bin.count;
        }
        // 左から・右から積み上げた面積と数
        std::array<float, kBinCount - 1> left_area{};
        std::array<std::uint32_t, kBinCount - 1> left_count{};
        Box left_box;
        std::uint32_t left_sum = 0;
        for (std::size_t bin = 0; bin + 1 < kBinCount; ++bin) {
            left_box.grow(bins.at(bin).box);
            left_sum += bins.at(bin).count;
            left_area.at(bin) = left_box.halfArea();
            left_count.at(bin) = left_sum;
        }
        Box right_box;
        std::uint32_t right_sum = 0;
        for (std::size_t bin = kBinCount - 1; bin > 0; --bin) {
            right_box.grow(bins.at(bin).box);
            right_sum += bins.at(bin).count;
            const std::size_t split = bin - 1; // split 以下が左
            const float cost = (static_cast<float>(left_count.at(split)) * left_area.at(split))
                               + (static_cast<float>(right_sum) * right_box.halfArea());
            if (left_count.at(split) > 0 && right_sum > 0 && cost < best.cost) {
                best = Split{.axis = axis, .bin = static_cast<int>(split), .cost = cost};
            }
        }
    }
    return best;
}

/// ノードの三角形を囲む箱と、三角形の中心を囲む箱
struct NodeBoxes
{
    Box triangles;
    Box centroids;
};

/// [first, last) の三角形を 2 つに分けて並べ替え、右の先頭の位置を返す。葉にするなら nullopt。
/// 分けた方が安いときだけ分ける。分けられない・得にならなくても、大きすぎる葉は半分に分ける
std::optional<std::size_t> partitionNode(std::vector<BuildTriangle>& triangles,
                                         std::size_t first,
                                         std::size_t last,
                                         const NodeBoxes& boxes)
{
    const auto span = static_cast<std::uint32_t>(last - first);
    if (span <= kLeafSize) {
        return std::nullopt;
    }
    const Box& centroids = boxes.centroids;
    const Split split = findSplit(triangles, first, last, centroids);
    const float leaf_cost = static_cast<float>(span) * boxes.triangles.halfArea();
    if (split.axis >= 0 && (split.cost < leaf_cost || span > kMaxLeafSize)) {
        const float axis_min = centroids.min[split.axis];
        const float scale = static_cast<float>(kBinCount) / (centroids.max[split.axis] - axis_min);
        const auto begin = std::next(triangles.begin(), static_cast<std::ptrdiff_t>(first));
        const auto end = std::next(triangles.begin(), static_cast<std::ptrdiff_t>(last));
        const auto right = std::partition(begin, end, [&](const BuildTriangle& triangle) {
            return binOf(triangle, split.axis, axis_min, scale) <= split.bin;
        });
        return first + static_cast<std::size_t>(std::distance(begin, right));
    }
    if (span > kMaxLeafSize) {
        return first + (span / 2); // 中心がそろっている：番号の順で半分に分ける
    }
    return std::nullopt;
}

/// レイと箱が [0, max_distance] で交わるなら、入る距離。交わらなければ +∞
float hitBox(const MeshBvh::Node& node,
             const glm::vec3& origin,
             const glm::vec3& inverse_direction,
             float max_distance) noexcept
{
    const glm::vec3 to_min = (node.min - origin) * inverse_direction;
    const glm::vec3 to_max = (node.max - origin) * inverse_direction;
    const glm::vec3 entry = glm::min(to_min, to_max);
    const glm::vec3 leave = glm::max(to_min, to_max);
    const float enter = std::max({entry.x, entry.y, entry.z, 0.0F});
    const float exit = std::min({leave.x, leave.y, leave.z, max_distance});
    return enter <= exit ? enter : std::numeric_limits<float>::infinity();
}

} // namespace

MeshBvh::MeshBvh(const Mesh& mesh)
{
    const std::size_t count = mesh.triangleCount();
    if (count == 0) {
        return;
    }
    std::vector<BuildTriangle> triangles(count);
    for (std::size_t index = 0; index < count; ++index) {
        BuildTriangle& triangle = triangles.at(index);
        for (std::size_t corner = 0; corner < 3; ++corner) {
            triangle.box.grow(mesh.positions.at(mesh.indices.at((index * 3) + corner)));
        }
        triangle.centroid = (triangle.box.min + triangle.box.max) * kHalf;
        triangle.index = static_cast<std::uint32_t>(index);
    }

    m_nodes.reserve((count * 2) - 1);
    m_nodes.push_back(Node{.first = 0, .count = static_cast<std::uint32_t>(count)});
    std::vector<std::size_t> pending{0};
    while (!pending.empty()) {
        const std::size_t node_index = pending.back();
        pending.pop_back();
        const std::size_t first = m_nodes.at(node_index).first;
        const std::size_t last = first + m_nodes.at(node_index).count;

        NodeBoxes boxes;
        for (std::size_t index = first; index < last; ++index) {
            boxes.triangles.grow(triangles.at(index).box);
            boxes.centroids.grow(triangles.at(index).centroid);
        }
        m_nodes.at(node_index).min = boxes.triangles.min;
        m_nodes.at(node_index).max = boxes.triangles.max;
        const std::optional<std::size_t> split_at = partitionNode(triangles, first, last, boxes);
        if (!split_at) {
            continue; // 葉にする
        }
        const std::size_t middle = *split_at;

        const auto left_index = static_cast<std::uint32_t>(m_nodes.size());
        m_nodes.push_back(Node{.first = static_cast<std::uint32_t>(first),
                               .count = static_cast<std::uint32_t>(middle - first)});
        m_nodes.push_back(Node{.first = static_cast<std::uint32_t>(middle),
                               .count = static_cast<std::uint32_t>(last - middle)});
        m_nodes.at(node_index).first = left_index;
        m_nodes.at(node_index).count = 0;
        pending.push_back(left_index);
        pending.push_back(left_index + 1);
    }

    // 葉の並びの順に、交差の計算に使う形で写す
    m_triangles.reserve(count);
    for (const BuildTriangle& triangle : triangles) {
        const std::size_t base = static_cast<std::size_t>(triangle.index) * 3;
        const glm::vec3& corner0 = mesh.positions.at(mesh.indices.at(base));
        const glm::vec3& corner1 = mesh.positions.at(mesh.indices.at(base + 1));
        const glm::vec3& corner2 = mesh.positions.at(mesh.indices.at(base + 2));
        m_triangles.push_back(Triangle{.v0 = corner0,
                                       .edge1 = corner1 - corner0,
                                       .edge2 = corner2 - corner0,
                                       .index = triangle.index});
    }
}

Bounds MeshBvh::bounds() const noexcept
{
    if (m_nodes.empty()) {
        return Bounds{};
    }
    return Bounds{.min = m_nodes.front().min, .max = m_nodes.front().max};
}

std::optional<RayHit> MeshBvh::intersect(const Triangle& triangle,
                                         const Ray& ray,
                                         bool cull_back_faces) noexcept
{
    // Möller–Trumbore
    const glm::vec3 pvec = glm::cross(ray.direction, triangle.edge2);
    const float determinant = glm::dot(triangle.edge1, pvec);
    // determinant > 0 なら表（反時計回りの面がレイの側を向く）
    if (std::abs(determinant) < kParallelEpsilon || (cull_back_faces && determinant < 0.0F)) {
        return std::nullopt;
    }
    const float inverse = 1.0F / determinant;
    const glm::vec3 to_origin = ray.origin - triangle.v0;
    const float bary_u = glm::dot(to_origin, pvec) * inverse;
    if (bary_u < 0.0F || bary_u > 1.0F) {
        return std::nullopt;
    }
    const glm::vec3 qvec = glm::cross(to_origin, triangle.edge1);
    const float bary_v = glm::dot(ray.direction, qvec) * inverse;
    if (bary_v < 0.0F || bary_u + bary_v > 1.0F) {
        return std::nullopt;
    }
    const float distance = glm::dot(triangle.edge2, qvec) * inverse;
    if (distance < 0.0F) {
        return std::nullopt;
    }
    return RayHit{.triangle = triangle.index,
                  .distance = distance,
                  .position = ray.origin + (ray.direction * distance),
                  .barycentric = {bary_u, bary_v},
                  .frontFace = determinant > 0.0F};
}

std::optional<RayHit> MeshBvh::raycast(const Ray& ray, const RaycastOptions& options) const
{
    if (m_nodes.empty()) {
        return std::nullopt;
    }
    // 軸に平行なレイでは 1 / 0 = ±∞ になり、箱との判定はそのまま正しく働く
    const glm::vec3 inverse_direction = 1.0F / ray.direction;
    std::optional<RayHit> best;
    float best_distance = options.maxDistance;

    std::array<std::uint32_t, kStackSize> stack{};
    std::size_t depth = 0;
    if (std::isinf(hitBox(m_nodes.front(), ray.origin, inverse_direction, best_distance))) {
        return std::nullopt;
    }
    stack.at(depth++) = 0;
    while (depth > 0) {
        const Node& node = m_nodes.at(stack.at(--depth));
        if (node.count > 0) {
            // 葉：三角形と交差を求める
            for (std::uint32_t offset = 0; offset < node.count; ++offset) {
                const auto hit = intersect(m_triangles.at(node.first + offset),
                                           ray,
                                           options.cullBackFaces);
                if (hit && hit->distance < best_distance) {
                    best_distance = hit->distance;
                    best = hit;
                }
            }
            continue;
        }
        // 枝：近い子を後に積んで先に調べる
        const std::uint32_t left = node.first;
        const std::uint32_t right = node.first + 1;
        float left_distance = hitBox(m_nodes.at(left), ray.origin, inverse_direction, best_distance);
        float right_distance = hitBox(m_nodes.at(right),
                                      ray.origin,
                                      inverse_direction,
                                      best_distance);
        std::uint32_t near_child = left;
        std::uint32_t far_child = right;
        if (right_distance < left_distance) {
            std::swap(near_child, far_child);
            std::swap(left_distance, right_distance);
        }
        if (!std::isinf(right_distance) && depth < kStackSize) {
            stack.at(depth++) = far_child;
        }
        if (!std::isinf(left_distance) && depth < kStackSize) {
            stack.at(depth++) = near_child;
        }
    }
    return best;
}

SurfacePoint describeHit(const Mesh& mesh, const RayHit& hit)
{
    const std::size_t base = static_cast<std::size_t>(hit.triangle) * 3;
    const std::uint32_t corner0 = mesh.indices.at(base);
    const std::uint32_t corner1 = mesh.indices.at(base + 1);
    const std::uint32_t corner2 = mesh.indices.at(base + 2);
    const float weight1 = hit.barycentric.x;
    const float weight2 = hit.barycentric.y;
    const float weight0 = 1.0F - weight1 - weight2;

    SurfacePoint point;
    const glm::vec3 normal = (mesh.normals.at(corner0) * weight0)
                             + (mesh.normals.at(corner1) * weight1)
                             + (mesh.normals.at(corner2) * weight2);
    const float length = glm::length(normal);
    if (length > 0.0F) {
        point.normal = normal / length;
    } else {
        // 補間で打ち消し合った：面の向きを使う
        const glm::vec3& origin = mesh.positions.at(corner0);
        point.normal = glm::normalize(
            glm::cross(mesh.positions.at(corner1) - origin, mesh.positions.at(corner2) - origin));
    }
    if (mesh.hasUvs()) {
        point.uv = (mesh.uvs.at(corner0) * weight0) + (mesh.uvs.at(corner1) * weight1)
                   + (mesh.uvs.at(corner2) * weight2);
    }
    // 三角形を含む区分のマテリアル。区分が無ければマテリアル 0
    const auto first_index = static_cast<std::uint32_t>(base);
    for (const Submesh& submesh : mesh.submeshes) {
        if (first_index >= submesh.firstIndex
            && first_index < submesh.firstIndex + submesh.indexCount) {
            point.materialIndex = submesh.materialIndex;
            break;
        }
    }
    return point;
}

} // namespace ppa3d::core
