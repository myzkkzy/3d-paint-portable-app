#pragma once

// RHI の値の型（#36、ADR-030）。Vulkan の型の代わりに render が使う。
//   粒度は Vulkan / WebGPU に近づける（architecture.md 4.1）。今使うものだけを定義し、必要になったら足す。

#include "rhi/Handle.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>

namespace ppa3d::rhi {

/// frames-in-flight の数（フレームごとに持つ UBO などの数）
inline constexpr std::uint32_t kFramesInFlight = 2;

/// 色（リニア。ADR-012）。sRGB の形式に書くときは GPU が変換する
struct Color
{
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;
    float a = 1.0F;
};

/// 画素・頂点の形式
enum class Format : std::uint8_t {
    Undefined,
    R8Unorm,
    R8G8Unorm,
    R16Unorm,
    R16G16Unorm,
    R8G8B8A8Unorm,
    R8G8B8A8Srgb,
    B8G8R8A8Unorm,
    B8G8R8A8Srgb,
    /// 半精度の浮動小数点（HDR の環境光と前計算の結果。#107、ADR-073）
    R16G16Float,
    R16G16B16A16Float,
    R32G32Float,
    R32G32B32Float,
    R32G32B32A32Float,
    D16Unorm,
    X8D24UnormPack32,
    D32Float,
};

/// ビットの組み合わせとして使う enum（BufferUsage など）。特殊化して true にすると | と hasAny が使える
template<class E>
inline constexpr bool kFlagEnum = false;

template<class E>
concept FlagEnum = std::is_enum_v<E> && kFlagEnum<E>;

template<FlagEnum E>
[[nodiscard]] constexpr E operator|(E lhs, E rhs) noexcept
{
    using U = std::underlying_type_t<E>;
    // 組み合わせた値は列挙子に無いが、ビットの組み合わせとして使う enum なので正しい
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
    return static_cast<E>(static_cast<U>(lhs) | static_cast<U>(rhs));
}

/// lhs と rhs に共通のビットがあるか
template<FlagEnum E>
[[nodiscard]] constexpr bool hasAny(E lhs, E rhs) noexcept
{
    using U = std::underlying_type_t<E>;
    return (static_cast<U>(lhs) & static_cast<U>(rhs)) != 0;
}

/// バッファの使い道（組み合わせてよい）。転送先には自動でなる
enum class BufferUsage : std::uint8_t {
    None = 0,
    Vertex = 1U << 0U,
    Index = 1U << 1U,
    Uniform = 1U << 2U,
    TransferSource = 1U << 3U,
};
template<>
inline constexpr bool kFlagEnum<BufferUsage> = true;

/// バッファのメモリの種類（ADR-023、ADR-025）
enum class MemoryUsage : std::uint8_t {
    /// GPU のメモリ（頂点・インデックスなど）。Device::uploadBuffer で送る
    Device,
    /// GPU だけが読むメモリ。いつもステージングで送る
    DeviceOnly,
    /// CPU からいつでも書けるメモリ（毎フレーム書き換える UBO など）。Device::writeBuffer で書く
    HostVisible,
    /// GPU が転送で書き、後で転送で読む、CPU 側のメモリ（Undo のタイル。#89、ADR-053）。
    /// GPU のメモリを使わずに、大きなデータを置いておく。CPU からは読み書きしない
    HostStorage,
};

/// GPU メモリの使い方（#102、N-15、ADR-066）。GPU 側のメモリ（DEVICE_LOCAL のヒープ）の合計。
/// オンボード GPU では、メインメモリのうち GPU が使える分になる
struct GpuMemoryStatus
{
    /// このアプリが使っている量（VK_EXT_memory_budget が無ければ、VMA で確保した量）
    std::uint64_t usedBytes = 0;
    /// このアプリが使える量の見積もり（ほかのアプリの使用で増減する。拡張が無ければヒープの 80%）
    std::uint64_t budgetBytes = 0;
    /// budget をドライバから取れたか（VK_EXT_memory_budget）
    bool budgetFromDriver = false;
    /// 起動してから、GPU のメモリを確保できなかった回数（テクスチャ・バッファ）
    std::uint32_t allocationFailures = 0;
};

/// テクスチャの読み戻しの途中経過（#86）
enum class ReadbackStatus : std::uint8_t {
    Pending, ///< GPU がまだ終わっていない
    Ready,   ///< 読める
    Failed,  ///< 読めない（理由はログに出す）
};

/// テクスチャの使い道（組み合わせてよい）。転送先には自動でなる
enum class TextureUsage : std::uint8_t {
    None = 0,
    Sampled = 1U << 0U,
    ColorTarget = 1U << 1U,
    TransferSource = 1U << 2U,
    /// 深度の描画先（深度の形式のとき。#82）
    DepthTarget = 1U << 3U,
};
template<>
inline constexpr bool kFlagEnum<TextureUsage> = true;

/// シェーダーの段階（組み合わせてよい）
enum class ShaderStage : std::uint8_t {
    None = 0,
    Vertex = 1U << 0U,
    Fragment = 1U << 1U,
};
template<>
inline constexpr bool kFlagEnum<ShaderStage> = true;

enum class IndexType : std::uint8_t {
    Uint16,
    Uint32,
};

/// 描かない面（表は反時計回り。ADR-025）
enum class CullMode : std::uint8_t {
    None,
    Back,
    Front,
};

/// BindGroup に結び付けるものの種類
enum class BindingType : std::uint8_t {
    UniformBuffer,
    /// テクスチャとサンプラーの組（GLSL の sampler2D。#81）
    SampledTexture,
};

/// テクスチャを読むときの補間
enum class Filter : std::uint8_t {
    Nearest,
    Linear,
};

/// UV が 0〜1 の外に出たときの読み方
enum class AddressMode : std::uint8_t {
    Repeat,
    ClampToEdge,
};

/// 描くときの色の混ぜ方
enum class BlendState : std::uint8_t {
    /// 上書きする
    None,
    /// 不透明度で重ねる（色：src × a + dst × (1 − a)、不透明度：a + dst × (1 − a)。#81）
    AlphaBlend,
    /// 成分ごとに大きいほうを残す（max(src, dst)。ストロークのマスク。#82）
    Max,
    // 以下はレイヤーのブレンドモード（#92、ADR-056）。不透明度はどれも AlphaBlend と同じ（a + dst × (1 − a)）
    /// 色を掛ける（色：src × dst）。シェーダーは mix(1, 色, a) を出す
    Multiply,
    /// スクリーン（色：src × (1 − dst) + dst）。シェーダーは 色 × a を出す
    Screen,
    /// 足す（色：src + dst）。シェーダーは 色 × a を出す
    Additive,
};

struct Extent2D
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    friend constexpr bool operator==(const Extent2D &, const Extent2D &) = default;
};

/// 描画先の形式（パイプラインは描画先の形式に合わせて作る）
struct RenderTargetFormats
{
    Format color = Format::Undefined;
    /// 深度バッファを付けないなら Undefined
    Format depth = Format::Undefined;

    friend constexpr bool operator==(const RenderTargetFormats &,
                                     const RenderTargetFormats &) = default;
};

struct BufferDesc
{
    /// バイト数（0 は不可）
    std::uint64_t size = 0;
    BufferUsage usage = BufferUsage::None;
    MemoryUsage memory = MemoryUsage::Device;
    /// デバッグ用の名前（debug utils とログ）
    std::string_view name;
};

/// 2D のテクスチャ。作った直後は透明な黒で、シェーダーから読める
struct TextureDesc
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    Format format = Format::R8G8B8A8Srgb;
    TextureUsage usage = TextureUsage::Sampled;
    /// ミップマップの段数（1 以上。mipLevelCount で全段の数を求める）。
    /// GPU がその形式の縮小コピー（blit）に対応していなければ 1 段で作る（ログに出す）
    std::uint32_t mipLevels = 1;
    std::string_view name;
};

/// 幅 × 高さのテクスチャのミップマップの全段の数（1×1 まで）
[[nodiscard]] constexpr std::uint32_t mipLevelCount(std::uint32_t width,
                                                    std::uint32_t height) noexcept
{
    std::uint32_t levels = 1;
    for (std::uint32_t size = width > height ? width : height; size > 1; size /= 2) {
        ++levels;
    }
    return levels;
}

struct SamplerDesc
{
    Filter filter = Filter::Linear;
    AddressMode addressMode = AddressMode::Repeat;
    /// ミップマップを段の間で補間して読むか（false なら 0 段目だけを読む）
    bool mipmaps = true;
    /// 異方性フィルタで読む点の数の上限（1 なら使わない。mipmaps が true のときだけ効く）。
    /// GPU が対応していなければ使わない
    float maxAnisotropy = 1.0F;
    /// 読むミップマップの段に足す値（負なら細かい段を読む。mipmaps が true のときだけ効く）
    float mipLodBias = 0.0F;
    std::string_view name;
};

/// 頂点バッファの並び（1 頂点ごとに進む）
struct VertexBinding
{
    std::uint32_t binding = 0;
    /// 1 頂点のバイト数
    std::uint32_t stride = 0;
};

/// 頂点シェーダーの入力 1 つ
struct VertexAttribute
{
    std::uint32_t location = 0;
    std::uint32_t binding = 0;
    Format format = Format::R32G32B32Float;
    /// 頂点の先頭からのバイト数
    std::uint32_t offset = 0;
};

/// BindGroup の中身の並び（descriptor set layout の binding 1 つ）
struct BindGroupLayoutEntry
{
    std::uint32_t binding = 0;
    BindingType type = BindingType::UniformBuffer;
    /// どのシェーダーから読むか
    ShaderStage stages = ShaderStage::Vertex;
};

/// BindGroup に結び付けるもの 1 つ。UBO なら buffer、テクスチャなら texture と sampler を指定する
struct BindGroupEntry
{
    std::uint32_t binding = 0;
    BufferHandle buffer{};
    std::uint64_t offset = 0;
    /// バイト数。0 ならバッファの最後まで
    std::uint64_t size = 0;
    TextureHandle texture{};
    SamplerHandle sampler{};
};

struct PushConstantRange
{
    ShaderStage stages = ShaderStage::None;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
};

/// dynamic rendering 用の描画パイプライン（三角形のリスト。viewport と scissor は記録時に決める）
struct GraphicsPipelineDesc
{
    ShaderHandle vertexShader;
    ShaderHandle fragmentShader;
    /// 描画先の形式。深度の形式は、描画先に深度バッファがあれば深度テストを使わなくても渡す
    RenderTargetFormats targets;
    /// 深度テストと深度の書き込みをするか（reverse-Z：GREATER で比べる。ADR-024）
    bool depthTest = false;
    std::span<const VertexBinding> vertexBindings;
    std::span<const VertexAttribute> vertexAttributes;
    /// set 0 から順に
    std::span<const BindGroupLayoutHandle> bindGroupLayouts;
    std::span<const PushConstantRange> pushConstantRanges;
    CullMode cullMode = CullMode::None;
    BlendState blend = BlendState::None;
    std::string_view name;
};

struct Viewport
{
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
    float minDepth = 0.0F;
    float maxDepth = 1.0F;
};

struct Rect2D
{
    std::int32_t x = 0;
    std::int32_t y = 0;
    Extent2D extent;
};

/// テクスチャへの描画（CommandList::beginRendering）。色と深度の少なくとも一方に描く
struct TextureRenderDesc
{
    /// 色の描画先（TextureUsage::ColorTarget で作ったもの）。mipLevel の段に描く。深度だけに描くなら無効なハンドル
    TextureHandle target;
    /// 色を描くミップマップの段（#107、ADR-073。環境光の前計算で段ごとに描く）。深度は 0 段目だけ
    std::uint32_t mipLevel = 0;
    /// 始めに塗りつぶす色。空なら前の中身に重ねる
    std::optional<Color> clearColor;
    /// 深度の描画先（TextureUsage::DepthTarget で作ったもの。#82）。使わなければ無効なハンドル。
    /// 色と両方に描くなら同じ大きさにする
    TextureHandle depthTarget{};
    /// 始めに塗りつぶす深度。空なら前の中身に重ねる
    std::optional<float> clearDepth;
};

/// テクスチャのコピー（CommandList::copyTexture。#82）
struct TextureCopy
{
    /// 写す元（TextureUsage::TransferSource で作ったもの）
    TextureHandle source;
    /// 写す先。元と同じ大きさ・形式
    TextureHandle destination;
    /// 写す四角（0 段目。元と先で同じ位置）。空なら全体（#89）
    std::span<const Rect2D> regions;
};

/// テクスチャの 0 段目の四角と、バッファの中の位置（CommandList::copyTextureToBuffer・copyBufferToTexture。#89）。
/// バッファの中では、四角の行を隙間なく並べる（1 行は幅 × 1 テクセルのバイト数）
struct BufferTextureRegion
{
    std::uint64_t bufferOffset = 0;
    Rect2D rect;
};

} // namespace ppa3d::rhi
