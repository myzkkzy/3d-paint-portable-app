#pragma once

// 三角形の BVH とレイキャスト（#79、ADR-005、ADR-009、ADR-041）
//   マウスの位置から飛ばしたレイが当たる面を、CPU だけで求める（GPU からの読み戻しはしない）。
//   ブラシカーソル（#80）・スポイト（#119）・塗りつぶし（#120）の対象を決めるのに使う。
//   作るときに三角形の頂点の位置を写して持つので、作った後は元の Mesh が無くても当たりを求められる。
//   当たった所の UV・法線・マテリアルは、describeHit で元の Mesh から求める

#include "core/Bounds.h"
#include "core/Ray.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace ppa3d::core {

struct Mesh;

/// raycast の調べ方
struct RaycastOptions
{
    /// これより遠い当たりは数えない
    float maxDistance = std::numeric_limits<float>::max();
    /// 裏向きの面（反時計回りの表をレイの側に向けていない面）に当てない。
    /// 既定は当てる（薄い板の裏や、両面に見える面を選べるように）
    bool cullBackFaces = false;
};

/// レイが当たった所
struct RayHit
{
    /// 三角形の番号（Mesh::indices の 3 つ目ごと）
    std::uint32_t triangle = 0;
    /// レイの始点からの距離
    float distance = 0.0F;
    /// 当たった位置
    glm::vec3 position{0.0F};
    /// 重心座標の 2 頂点目・3 頂点目の重み（1 頂点目は 1 − x − y）
    glm::vec2 barycentric{0.0F};
    /// 表（反時計回りの面）に当たったか
    bool frontFace = true;
};

/// 当たった所の面の情報（describeHit）
struct SurfacePoint
{
    /// 頂点の法線を補間して長さ 1 にしたもの（表に当たったときの向き）
    glm::vec3 normal{0.0F, 0.0F, 1.0F};
    /// UV（チャンネル 0）を補間したもの。モデルに UV が無ければ空
    std::optional<glm::vec2> uv;
    /// Model::materials の番号（どのテクスチャセットか）
    std::uint32_t materialIndex = 0;
};

/// 三角形の BVH。SAH をビンで近似して分ける（ADR-041）
class MeshBvh
{
public:
    /// 三角形が無ければ、何にも当たらない BVH
    MeshBvh() = default;
    /// mesh の三角形から作る
    explicit MeshBvh(const Mesh& mesh);

    /// ray にいちばん近く当たった三角形。当たらなければ nullopt
    [[nodiscard]] std::optional<RayHit> raycast(const Ray& ray,
                                                const RaycastOptions& options = {}) const;

    [[nodiscard]] std::size_t triangleCount() const noexcept { return m_triangles.size(); }
    [[nodiscard]] std::size_t nodeCount() const noexcept { return m_nodes.size(); }
    /// 全体を囲む箱（三角形が無ければ原点の大きさ 0 の箱）
    [[nodiscard]] Bounds bounds() const noexcept;

    /// ノード（32 バイト）。count > 0 なら葉で、first から count 個の三角形を持つ。
    /// count == 0 なら枝で、子は first と first + 1
    struct Node
    {
        glm::vec3 min{0.0F};
        std::uint32_t first = 0;
        glm::vec3 max{0.0F};
        std::uint32_t count = 0;
    };

private:
    /// 交差の計算用に並べ替えた三角形（v0 と 2 辺）
    struct Triangle
    {
        glm::vec3 v0{0.0F};
        glm::vec3 edge1{0.0F};
        glm::vec3 edge2{0.0F};
        /// Mesh の三角形の番号
        std::uint32_t index = 0;
    };

    /// レイと三角形 1 つの当たり（距離 0 以上）。当たらなければ nullopt
    [[nodiscard]] static std::optional<RayHit> intersect(const Triangle& triangle,
                                                         const Ray& ray,
                                                         bool cull_back_faces) noexcept;

    std::vector<Node> m_nodes;
    std::vector<Triangle> m_triangles;
};

/// hit が当たった所の法線・UV・マテリアルを mesh から求める。mesh は BVH を作ったものと同じであること
[[nodiscard]] SurfacePoint describeHit(const Mesh& mesh, const RayHit& hit);

} // namespace ppa3d::core
