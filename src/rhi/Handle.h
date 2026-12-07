#pragma once

// GPU のリソースのハンドル（#36、ADR-030）
//   render は Vulkan のオブジェクトやポインタを持たず、番号（index）と世代（generation）だけを持つ。
//   破棄した後に同じ番号が使い回されても世代が変わるので、古いハンドルで別のリソースを触らない。

#include <cstdint>

namespace ppa3d::rhi {

/// Tag で種類を区別するハンドル。既定値（世代 0）は「無い」を表す
template<class Tag>
struct Handle
{
    std::uint32_t index = 0;
    /// 1 から始まる。0 は無効
    std::uint32_t generation = 0;

    [[nodiscard]] constexpr bool valid() const noexcept { return generation != 0; }
    friend constexpr bool operator==(const Handle &, const Handle &) = default;
};

struct BufferTag;
struct TextureTag;
struct ShaderTag;
struct PipelineTag;
struct BindGroupLayoutTag;
struct BindGroupTag;
struct SamplerTag;
struct ReadbackTag;

using BufferHandle = Handle<BufferTag>;
using TextureHandle = Handle<TextureTag>;
using ShaderHandle = Handle<ShaderTag>;
using PipelineHandle = Handle<PipelineTag>;
/// descriptor set layout に当たる
using BindGroupLayoutHandle = Handle<BindGroupLayoutTag>;
/// descriptor set に当たる
using BindGroupHandle = Handle<BindGroupTag>;
/// テクスチャの読み方（補間・端の扱い）
using SamplerHandle = Handle<SamplerTag>;
/// テクスチャの読み戻し 1 回分（#86）
using ReadbackHandle = Handle<ReadbackTag>;

} // namespace ppa3d::rhi
