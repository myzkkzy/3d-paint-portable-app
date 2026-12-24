#pragma once

// ブラシ（#80、#82、ADR-009、ADR-042、ADR-044）
//   ブラシは画面上の円で当てる（ADR-009）ので、大きさは画面の論理ピクセルの半径で持つ。
//   色・不透明度・硬さを変える画面はブラシの設定パネル（#84）で作る。
//   ストロークで塗るチャンネルは、いくつでも同時に選べる（#104、ADR-070）。マスク・不透明度・硬さはどのチャンネルでも共通

#include "core/Channel.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <optional>
#include <span>
#include <vector>

namespace ppa3d::core {

/// ブラシの半径の範囲と既定値（論理ピクセル）
constexpr float kMinBrushRadius = 1.0F;
constexpr float kMaxBrushRadius = 500.0F;
constexpr float kDefaultBrushRadius = 25.0F;
/// [ ] で 1 段変えるときの倍率
constexpr float kBrushRadiusStep = 1.25F;
/// 不透明度と硬さの既定値（0〜1）
constexpr float kDefaultBrushOpacity = 1.0F;
constexpr float kDefaultBrushHardness = 0.8F;
/// ラフネス・メタリック・高さで塗る値の既定値（0〜1。ADR-070）
constexpr float kDefaultPaintRoughness = 0.5F;
constexpr float kDefaultPaintMetallic = 0.0F;
constexpr float kDefaultPaintHeight = 0.5F;

/// 法線で塗る傾きの最大と既定値（度。ADR-075）。90° に近い法線は RGBA8 で粗く、陰影も破綻するので 80° まで
constexpr float kMaxNormalTilt = 80.0F;
constexpr float kDefaultNormalTilt = 30.0F;
/// 1 周（度）
constexpr float kFullTurnDegrees = 360.0F;

/// ブラシで塗る法線の向き（#109、ADR-075）。タンジェント空間で、テクスチャの上を基準にする
struct NormalDirection
{
    /// 傾く向き（度。0 以上 360 未満）。0 がテクスチャの右（U が増える向き）、90 が上
    float direction = 0.0F;
    /// 面の外向きからの傾き（度。0〜kMaxNormalTilt）。0 なら平ら
    float tilt = kDefaultNormalTilt;
};

/// normal の向きの、タンジェント空間の法線（長さ 1。OpenGL の約束：y はテクスチャの上）
[[nodiscard]] glm::vec3 tangentNormal(const NormalDirection& normal) noexcept;

/// ストロークで塗るチャンネルと、ベースカラー以外で塗る値（#104、ADR-070）
struct PaintChannels
{
    /// チャンネルごとに塗るか（channelIndex の順）。既定はベースカラーだけ
    std::array<bool, kChannelCount> enabled{true, false, false, false, false};
    /// ラフネス・メタリック・高さで塗る値（0〜1。channelIndex の順）。
    /// ベースカラーは Brush::color、法線は normal で塗るので使わない
    std::array<float, kChannelCount> values{0.0F,
                                            kDefaultPaintRoughness,
                                            kDefaultPaintMetallic,
                                            kDefaultPaintHeight,
                                            0.0F};
    /// 法線で塗る向き
    NormalDirection normal{};
};

/// 1 回のストロークで 1 つのチャンネルに塗る値
struct ChannelPaint
{
    Channel channel = Channel::BaseColor;
    /// 塗る値。ベースカラーは rgb にリニアの色、法線は 0〜1 に詰めた向き（packNormal）、ほかは rgb のどれにも同じ値（a は使わない）
    glm::vec4 value{0.0F};
};

/// channels で選んでいるチャンネルと、その値（kChannels の順）。color はベースカラーの色（リニア）
[[nodiscard]] std::vector<ChannelPaint> channelPaints(const PaintChannels& channels,
                                                      const glm::vec3& color);

/// 値を整える（0〜1 に収め、法線の傾きは範囲に、向きは 1 周の中に収める。NaN は既定値にする）
[[nodiscard]] PaintChannels clampPaintChannels(const PaintChannels& channels) noexcept;

/// ブラシの設定
struct Brush
{
    /// 画面上の半径（論理ピクセル。kMinBrushRadius〜kMaxBrushRadius）
    float radius = kDefaultBrushRadius;
    /// 塗る色（リニア）
    glm::vec3 color{0.0F};
    /// 不透明度（0〜1）。1 回のストロークの中では、何度重ねてもこれを超えない（ADR-044）
    float opacity = kDefaultBrushOpacity;
    /// 硬さ（0〜1）。円の中で濃さが落ち始める位置（半径に対する割合）。1 なら縁まで同じ濃さ
    float hardness = kDefaultBrushHardness;
    /// 塗るチャンネルと値
    PaintChannels channels{};
};

/// radius を範囲に収める
[[nodiscard]] float clampBrushRadius(float radius) noexcept;

/// 不透明度・硬さを 0〜1 に収める（NaN は既定値にする）
[[nodiscard]] float clampBrushOpacity(float opacity) noexcept;
[[nodiscard]] float clampBrushHardness(float hardness) noexcept;

/// 円の中心から distance（ピクセル）の所の濃さ（0〜1）。shaders/paint.frag と同じ式。
///   radius × hardness までは 1、そこから縁（radius）まで滑らかに 0 に落とす。
///   hardness が 1 でも、縁の 1 ピクセルはぼかす（輪郭のギザギザを抑える）
[[nodiscard]] float brushFalloff(float distance, float radius, float hardness) noexcept;

/// brush の半径を steps 段（正で大きく、負で小さく）変えた半径。1 段で kBrushRadiusStep 倍にして
/// 整数に丸め、小さいときでも 1 段で 1 ピクセルは変える。範囲に収める
[[nodiscard]] float stepBrushRadius(const Brush& brush, int steps) noexcept;

/// 画面に描くブラシカーソル（物理ピクセル。左上が原点、y は下向き）
struct BrushCursor
{
    /// 円の中心
    glm::vec2 center{0.0F};
    /// 円の半径
    float radius = kDefaultBrushRadius;
    /// 輪の線の太さ
    float lineWidth = 1.0F;
};

/// ブラシを画面に 1 回当てた所（物理ピクセル。左上が原点、y は下向き。#82）
struct BrushStamp
{
    /// 円の中心
    glm::vec2 center{0.0F};
    /// 円の半径
    float radius = kDefaultBrushRadius;
};

/// 画面上の四角（物理ピクセル。左上が原点、y は下向き）
struct ScreenRect
{
    glm::vec2 min{0.0F};
    glm::vec2 max{0.0F};
};

/// stamps の円をすべて囲む四角（縁に余裕を 1 ピクセル足し、大きさ extent の画面の外を切り落とす。#189、ADR-050）。
/// 四角の縁と外では、どのスタンプの濃さも 0 になる。画面に掛かるスタンプが無ければ空
[[nodiscard]] std::optional<ScreenRect> stampBounds(std::span<const BrushStamp> stamps,
                                                    const glm::vec2& extent) noexcept;

/// 1 フレームの間に塗るストロークの内容（#82、ADR-044）。viewport が作り、render が塗る
struct StrokeFrame
{
    /// このフレームでストロークを始める（カメラから見た深度を描き、ストロークのマスクを消す）
    bool begins = false;
    /// このフレームの最後で塗り終わる（マスクをレイヤーに書き込む）
    bool ends = false;
    /// このフレームの間に当てた所（古い順）
    std::vector<BrushStamp> stamps;
    /// 塗る色（リニア）・不透明度・硬さ（ストロークの間は変えない）
    glm::vec3 color{0.0F};
    float opacity = kDefaultBrushOpacity;
    float hardness = kDefaultBrushHardness;
    /// 塗るチャンネルと値（ストロークの間は変えない）
    PaintChannels channels{};
};

} // namespace ppa3d::core
