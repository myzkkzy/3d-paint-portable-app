#pragma once

// ペイントのチャンネル（#77、ADR-008、ADR-012、ADR-013、ADR-039）
//   チャンネルは列挙型と固定長の配列で扱い、チャンネルの数をほかの所に書かない（ADR-008）。
//   形式は GPU の API に依存しない列挙で表し、Vulkan の形式への対応は rhi/vulkan で行う。

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace ppa3d::core {

/// 描けるチャンネル（ADR-008）
enum class Channel : std::uint8_t {
    BaseColor,
    Roughness,
    Metallic,
    Height,
    Normal,
};

/// チャンネルの数
inline constexpr std::size_t kChannelCount = 5;

/// すべてのチャンネル（合成の順。法線は高さの後に重ねる。ADR-013）
inline constexpr std::array<Channel, kChannelCount> kChannels{
    Channel::BaseColor,
    Channel::Roughness,
    Channel::Metallic,
    Channel::Height,
    Channel::Normal,
};

/// チャンネルごとの値を持つ配列の番号
[[nodiscard]] constexpr std::size_t channelIndex(Channel channel) noexcept
{
    return static_cast<std::size_t>(channel);
}

/// テクスチャの形式（ADR-012、ADR-069）。どの形式も、塗っていない所を表す不透明度を持つ
enum class ChannelFormat : std::uint8_t {
    Rgba8Srgb,  ///< ベースカラー。サンプリングでリニアに、書き込みで sRGB に変わる。A は不透明度
    Rg8Unorm,   ///< ラフネス・メタリック。R は値、G は不透明度
    Rg16Unorm,  ///< 高さ（8bit では段差が出るため）。R は値、G は不透明度
    Rgba8Unorm, ///< 法線（タンジェント空間。0〜1 に詰めた値。ADR-013）。A は不透明度
};

/// 形式の数
inline constexpr std::size_t kChannelFormatCount = 4;

/// チャンネルのテクスチャの形式
[[nodiscard]] ChannelFormat channelFormat(Channel channel) noexcept;

/// 形式の 1 テクセルのバイト数
[[nodiscard]] std::uint32_t bytesPerTexel(ChannelFormat format) noexcept;

/// ファイル名・プロジェクトファイル・ログに使う名前（"baseColor" など。翻訳しない）
[[nodiscard]] std::string_view channelName(Channel channel) noexcept;

/// チャンネルごとの値（テクスチャをサンプリングしたときの値）。
///   ベースカラー：リニアの RGBA。ラフネス・メタリック・高さ：x だけを使う（0〜1）。
///   法線：タンジェント空間の向きを 0〜1 に詰めた値（平らなら (0.5, 0.5, 1)）
using ChannelValues = std::array<glm::vec4, kChannelCount>;

/// どのレイヤーも塗っていない所の値の既定（ADR-039）。ベースカラーは白
[[nodiscard]] ChannelValues defaultChannelValues() noexcept;

/// 法線（長さ 1）を 0〜1 に詰める（#109、ADR-075）。8bit の 128 がちょうど 0、255 が 1 になる
/// （shaders/include/normal_blend.glsl の packNormal と同じ）
[[nodiscard]] glm::vec3 packNormal(const glm::vec3& normal) noexcept;

} // namespace ppa3d::core
