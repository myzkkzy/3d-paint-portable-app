#pragma once

// 新規作成（#76、ADR-038）
//   モデルを開いたときに作るドキュメントの中身（テクスチャセットと解像度）を決める。
//   ドキュメントの実体（Document / TextureSet / Layer / Channel）は #77、GPU のテクスチャは #81 で、
//   ここで決めた NewDocumentPlan を受け取って作る。Qt・Vulkan に依存しない

#include <glm/vec4.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ppa3d::core {

struct Model;
struct UvReport;

/// テクスチャの解像度（正方形。1 辺の画素数は textureSize で得る）。F-20
enum class TextureResolution : std::uint8_t {
    Size256,
    Size512,
    Size1K,
    Size2K,
    Size4K,
    Size8K, ///< GPU の上限（maxImageDimension2D）を確かめてから使う。Vulkan 1.3 が保証するのは 4K まで
};

/// 選べる解像度（小さい順）
inline constexpr std::array kTextureResolutions{
    TextureResolution::Size256,
    TextureResolution::Size512,
    TextureResolution::Size1K,
    TextureResolution::Size2K,
    TextureResolution::Size4K,
    TextureResolution::Size8K,
};

/// 既定の解像度（ADR-038）。settings.ini の document/defaultTextureResolution で変えられる
inline constexpr TextureResolution kDefaultTextureResolution = TextureResolution::Size2K;

/// 1 辺の画素数（256〜8192 の 2 のべき乗）
[[nodiscard]] std::uint32_t textureSize(TextureResolution resolution) noexcept;

/// 設定ファイルと画面に出す名前（"256"・"512"・"1K"・"2K"・"4K"・"8K"）
[[nodiscard]] std::string_view toString(TextureResolution resolution) noexcept;

/// 設定ファイルの文字列を解像度にする。toString の名前（K は大文字・小文字のどちらでもよい）と、
/// 1 辺の画素数（"2048" など）を受け付ける。前後の空白は無視する。それ以外は nullopt
[[nodiscard]] std::optional<TextureResolution> parseTextureResolution(std::string_view text);

/// requested を、1 辺が max_size 以下になるまで下げた解像度（GPU の上限 maxImageDimension2D に合わせる。#81）。
/// requested が収まればそのまま。どれも収まらなければ一番小さい解像度
[[nodiscard]] TextureResolution fitTextureResolution(TextureResolution requested,
                                                     std::uint32_t max_size) noexcept;

/// テクスチャ 1 枚の大きさ（バイト）。mipmaps なら、1×1 までのミップマップを含める
[[nodiscard]] std::uint64_t textureBytes(TextureResolution resolution,
                                         std::uint32_t bytes_per_texel,
                                         bool mipmaps) noexcept;

/// 作るテクスチャセット（マテリアル 1 つ分）
struct TextureSetPlan
{
    /// Model::materials の番号
    std::uint32_t materialIndex = 0;
    /// マテリアルの名前（モデルに無ければ空）
    std::string name;
    /// ベースカラーを最初に塗りつぶす色（リニア。マテリアルの基本色）。
    /// 塗る前と後で見た目を変えないため。テクスチャには sRGB で入れる（ADR-012）
    glm::vec4 initialBaseColor{1.0F};
};

/// モデルを開いたときに作るドキュメントの中身
struct NewDocumentPlan
{
    /// すべてのテクスチャセットに共通の解像度
    TextureResolution resolution = kDefaultTextureResolution;
    /// 三角形を持つマテリアルごとに 1 つ（マテリアルの番号の順）。塗れるモデルなら 1 つ以上ある
    std::vector<TextureSetPlan> textureSets;
};

/// model を開いたときに作るドキュメントの中身を決める。
///   - テクスチャセットは、三角形を持つマテリアル（Submesh の materialIndex）ごとに 1 つ。
///     Submesh が無ければ、全体をマテリアル 0 とみなす（checkUvs と同じ。ADR-036）
///   - UV が無いなど、塗れない（uv_report.isPaintable() が false）なら nullopt（表示だけにする）
[[nodiscard]] std::optional<NewDocumentPlan> planNewDocument(const Model& model,
                                                             const UvReport& uv_report,
                                                             TextureResolution resolution);

} // namespace ppa3d::core
