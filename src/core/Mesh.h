#pragma once

// 読み込んだモデルの形（#32、ADR-026）。Qt・Vulkan・assimp に依存しない
//   モデル全体を 1 つの頂点の並びにまとめ（ノードの変換は反映済み）、マテリアルごとの区分（Submesh）で分ける。
//   座標系は右手系・y が上（ADR-025）、面の表は反時計回り、UV は左上が原点（glTF・Vulkan と同じ）。

#include "core/Bounds.h"
#include "core/Channel.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ppa3d::core {

/// マテリアルの 1 つのチャンネルに付いているテクスチャ（#110、ADR-076）
struct MaterialTexture
{
    /// Model::images の番号
    std::uint32_t image = 0;
    /// 画像の値に掛ける値。ベースカラー：xyz に基本色（リニア）。ラフネス・メタリック：x に係数。
    /// 法線：x に XY の強さ（glTF の normalTexture.scale）
    glm::vec4 factor{1.0F};
};

/// マテリアル
struct Material
{
    std::string name;
    /// 基本色（リニア。glTF の baseColorFactor）
    glm::vec4 baseColor{1.0F};
    /// ラフネス・メタリック（0〜1。glTF の roughnessFactor・metallicFactor）。ほかの形式では空（既定の値を使う）
    std::optional<float> roughness = std::nullopt;
    std::optional<float> metallic = std::nullopt;
    /// マテリアルに付いているテクスチャ（チャンネルごと。無ければ空。#110、ADR-076）
    std::array<std::optional<MaterialTexture>, kChannelCount> textures{};
};

/// 同じマテリアルの三角形の範囲（Mesh::indices の中の連続した範囲）
struct Submesh
{
    /// indices の中の最初の位置（3 の倍数）
    std::uint32_t firstIndex = 0;
    /// インデックスの数（3 の倍数）
    std::uint32_t indexCount = 0;
    /// Model::materials の番号
    std::uint32_t materialIndex = 0;
};

/// 三角形のメッシュ。positions・normals・uvs（あれば）・tangents（あれば）は同じ数
struct Mesh
{
    std::vector<glm::vec3> positions;
    /// 長さ 1 の法線（モデルに無ければ読み込むときに作る）
    std::vector<glm::vec3> normals;
    /// UV（チャンネル 0）。モデルに UV が無ければ空
    std::vector<glm::vec2> uvs;
    /// タンジェント（MikkTSpace。computeTangents で作る。ADR-034）。UV が無ければ空。
    ///   xyz：長さ 1 で法線に直交し、U が増える向き。w：+1 か -1。
    ///   bitangent = w × cross(normal, xyz) が、テクスチャの上（V が減る向き）を指す（glTF と同じ）
    std::vector<glm::vec4> tangents;
    /// 三角形のリスト（3 つずつ。表は反時計回り）
    std::vector<std::uint32_t> indices;
    /// マテリアルごとの区分。indices の全体を重ならずに覆う
    std::vector<Submesh> submeshes;

    [[nodiscard]] std::size_t vertexCount() const noexcept { return positions.size(); }
    [[nodiscard]] std::size_t triangleCount() const noexcept { return indices.size() / 3; }
    [[nodiscard]] bool hasUvs() const noexcept { return !uvs.empty(); }
    [[nodiscard]] bool hasTangents() const noexcept { return !tangents.empty(); }
};

/// モデルに付いている画像（#110、ADR-076）。画像のファイル（PNG・JPEG）の中身をそのまま持ち、
/// 画素には、レイヤーに読み込むときに 1 枚ずつ戻す（io::readModelTexture）
struct ModelImage
{
    /// ログと画面に出す名前（ファイル名など）
    std::string name;
    std::vector<std::uint8_t> bytes;
};

/// モデルのテクスチャを読み込めない理由
enum class SkippedTextureReason : std::uint8_t {
    NotFound,          ///< 画像のファイルが無い・開けない
    UnsupportedFormat, ///< 対応していない形式（WebP・KTX2・TGA など）か、大きすぎる・壊れている
    UnsupportedUv,     ///< 2 番目以降の UV や、UV の変形を使う（そのまま貼ると位置がずれる）
};

/// 読み込めないテクスチャ（利用者に知らせる）
struct SkippedTexture
{
    std::string name;
    SkippedTextureReason reason = SkippedTextureReason::NotFound;

    bool operator==(const SkippedTexture&) const = default;
};

/// 1 つのファイルから読み込んだモデル
struct Model
{
    Mesh mesh;
    /// Submesh::materialIndex が指す。モデルにマテリアルが無くても 1 つ（既定のマテリアル）はある
    std::vector<Material> materials;
    /// マテリアルのテクスチャの画像（MaterialTexture::image が指す）
    std::vector<ModelImage> images;
    /// マテリアルに付いているが、読み込めないテクスチャ
    std::vector<SkippedTexture> skippedTextures;
};

/// 頂点を囲む箱。頂点が無ければ原点の大きさ 0 の箱
[[nodiscard]] Bounds computeBounds(const Mesh& mesh) noexcept;

/// UV の範囲（#96。プロジェクトファイルに記録し、開いたモデルと比べる。ADR-057）
struct UvBounds
{
    glm::vec2 min{0.0F};
    glm::vec2 max{0.0F};
};

/// UV を囲む範囲（0〜1 の外の UV もそのまま含める）。UV が無ければ原点の大きさ 0 の範囲
[[nodiscard]] UvBounds computeUvBounds(const Mesh& mesh) noexcept;

/// 配列の長さ・インデックスの範囲・Submesh の覆い方が正しいか（読み込み結果の確認とテストに使う）
[[nodiscard]] bool isValid(const Model& model) noexcept;

} // namespace ppa3d::core
