#pragma once

// UV の検査（#73、F-21、ADR-035）
//   読み込んだモデルが塗れるかを調べる。UV が無い・UV の面積が 0 の三角形・UV の重なりを数える。
//   重なりは、同じマテリアル（テクスチャセット。F-18）の三角形どうしだけで数える（ADR-036）。
//   自動の UV 展開はしない（警告だけ。文言は app で作る）

#include <cstddef>

namespace ppa3d::core {

struct Mesh;

/// 格子の 1 辺のマスの数の上限の既定値
inline constexpr int kDefaultUvCheckResolution = 1024;
/// 調べるマスの数の目安の既定値（約 800 万）
inline constexpr double kDefaultUvCheckBudget = 8.0 * 1024.0 * 1024.0;

/// checkUvs の調べ方
struct UvCheckOptions
{
    /// 格子の 1 辺のマスの数の上限（UV の 1 枚 0〜1 を何マスに分けるか）
    int maxResolution = kDefaultUvCheckResolution;
    /// 三角形を塗るときに調べるマスの数の目安。UV が広く繰り返すモデルでは、これに収まるよう格子を粗くする
    double sampleBudget = kDefaultUvCheckBudget;
};

/// checkUvs の結果
struct UvReport
{
    /// UV があるか（Mesh::uvs が空でないか）
    bool hasUvs = false;
    /// 三角形の数
    std::size_t triangleCount = 0;
    /// UV の面積が 0 の三角形の数（UV が 1 点や線につぶれていて、塗っても色が付かない）
    std::size_t collapsedTriangles = 0;
    /// UV が、同じマテリアルのほかの三角形（または自分自身の、繰り返しで折り返した部分）と重なる三角形の数
    std::size_t overlappingTriangles = 0;
    /// UV の 1 枚のうち、三角形が使うマスの割合（0〜1。0〜1 の外の UV は折り返して数える）。
    /// マテリアルが複数あれば、マテリアルごとの割合の平均
    double coverage = 0.0;
    /// 三角形が使うマスの中で、2 回以上使われるマスの割合（0〜1）
    double overlapRatio = 0.0;
    /// 調べた格子の 1 辺のマスの数（UV が無ければ 0）
    int resolution = 0;

    /// 塗れる三角形が 1 つでもあるか
    [[nodiscard]] bool isPaintable() const noexcept
    {
        return hasUvs && collapsedTriangles < triangleCount;
    }
    [[nodiscard]] bool hasOverlap() const noexcept { return overlappingTriangles > 0; }
};

/// mesh の UV を調べる。
///   - マテリアルごとに別のテクスチャを持つので、マテリアル（Submesh の materialIndex）ごとに調べる。
///     Submesh が無ければ、全体を 1 つのマテリアルとみなす
///   - UV の 1 枚（0〜1）を格子に分け、各三角形が中心を含むマスを数える（GPU の塗り方と同じ）。
///     隣り合う三角形が共有する辺の上のマスは、どちらか一方だけが使う（左上の規則）
///   - 0〜1 の外の UV は、テクスチャの繰り返しと同じく 1 枚に折り返して数える
///   - UV が 1 枚の何百倍にも広がる三角形は、塗らずに重なりとして数える（時間がかかりすぎるため）
[[nodiscard]] UvReport checkUvs(const Mesh& mesh, const UvCheckOptions& options = {});

} // namespace ppa3d::core
