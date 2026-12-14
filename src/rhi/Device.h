#pragma once

// GPU のリソースを作る・壊す窓口（#36、ADR-030）。render はこれと CommandList だけで描く
//   リソースはハンドルで指す。作れなかったら無効なハンドル（valid() が false）や false を返し、理由はログに出す。
//   破棄は GPU がそのリソースを使い終わってから呼ぶこと（必要なら waitIdle で待つ）。
//   残ったリソースは Device の破棄で一緒に破棄される。

#include "rhi/Handle.h"
#include "rhi/Types.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

namespace ppa3d::rhi {

class Device
{
public:
    Device() = default;
    virtual ~Device() = default;

    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
    Device(Device&&) = delete;
    Device& operator=(Device&&) = delete;

    // バッファ

    [[nodiscard]] virtual BufferHandle createBuffer(const BufferDesc& desc) = 0;
    virtual void destroyBuffer(BufferHandle buffer) = 0;
    /// HostVisible のバッファに CPU で書き込む（毎フレームの UBO など）。GPU が使っている間に呼ばないこと
    [[nodiscard]] virtual bool writeBuffer(BufferHandle buffer,
                                           std::span<const std::byte> data,
                                           std::uint64_t offset)
        = 0;
    /// GPU のメモリのバッファに送り、GPU の完了を待つ（モデルの読み込みなど。毎フレームには使わない）
    [[nodiscard]] virtual bool uploadBuffer(BufferHandle buffer,
                                            std::span<const std::byte> data,
                                            std::uint64_t offset)
        = 0;

    // テクスチャ

    [[nodiscard]] virtual TextureHandle createTexture(const TextureDesc& desc) = 0;
    virtual void destroyTexture(TextureHandle texture) = 0;
    /// 0 段目の全体（行の隙間なし）を送り、GPU の完了を待つ。送った後はシェーダーから読める。
    /// ミップマップの 1 段目以降は更新しない（必要なら CommandList::generateMipmaps で作る）
    [[nodiscard]] virtual bool uploadTexture(TextureHandle texture, std::span<const std::byte> data)
        = 0;
    /// 作れるテクスチャの幅・高さの最大（maxImageDimension2D。Vulkan 1.3 が保証するのは 4096 以上）
    [[nodiscard]] virtual std::uint32_t maxTextureDimension() const noexcept = 0;
    /// 深度のテクスチャ・深度バッファの形式（深度の描画先にでき、シェーダーから読める。#82）
    [[nodiscard]] virtual Format depthTextureFormat() const noexcept = 0;

    // テクスチャの読み戻し（書き出し・保存。#86、ADR-048）。GPU を待たず、終わったかを後で調べる

    /// texture の 0 段目の全体を CPU に読み戻し始める（完了を待たない）。先に送ったフレームの描画の結果が入る。
    /// texture は色の形式で、TextureUsage::TransferSource を付けて作ること。終わるまで破棄しないこと。
    /// 始められなければ無効なハンドル
    [[nodiscard]] virtual ReadbackHandle beginReadback(TextureHandle texture) = 0;
    /// 終わったか（待たない）。無効なハンドルなら Failed
    [[nodiscard]] virtual ReadbackStatus readbackStatus(ReadbackHandle readback) = 0;
    /// 終わった読み戻しの中身を out に写す（行の隙間なし。大きさは 0 段目の全体と同じにする）
    [[nodiscard]] virtual bool copyReadback(ReadbackHandle readback, std::span<std::byte> out) = 0;
    /// 破棄する。終わっていなければ、GPU の完了を待ってから破棄する
    virtual void destroyReadback(ReadbackHandle readback) = 0;

    // サンプラー

    [[nodiscard]] virtual SamplerHandle createSampler(const SamplerDesc& desc) = 0;
    virtual void destroySampler(SamplerHandle sampler) = 0;

    // シェーダー（SPIR-V）

    [[nodiscard]] virtual ShaderHandle createShader(std::span<const std::uint32_t> spirv,
                                                    std::string_view name)
        = 0;
    /// .spv のファイルを読んで作る
    [[nodiscard]] virtual ShaderHandle loadShader(const std::filesystem::path& path) = 0;
    virtual void destroyShader(ShaderHandle shader) = 0;

    // BindGroup（シェーダーに渡すリソースのまとまり）

    [[nodiscard]] virtual BindGroupLayoutHandle createBindGroupLayout(
        std::span<const BindGroupLayoutEntry> entries, std::string_view name)
        = 0;
    virtual void destroyBindGroupLayout(BindGroupLayoutHandle layout) = 0;
    [[nodiscard]] virtual BindGroupHandle createBindGroup(BindGroupLayoutHandle layout,
                                                          std::span<const BindGroupEntry> entries,
                                                          std::string_view name)
        = 0;
    virtual void destroyBindGroup(BindGroupHandle group) = 0;

    // パイプライン

    [[nodiscard]] virtual PipelineHandle createGraphicsPipeline(const GraphicsPipelineDesc& desc) = 0;
    virtual void destroyPipeline(PipelineHandle pipeline) = 0;

    /// GPU の処理がすべて終わるまで待つ（モデルの差し替え・パイプラインの作り直しのときだけ）
    [[nodiscard]] virtual bool waitIdle() = 0;

    /// 描画先の深度バッファの形式（パイプラインの GraphicsPipelineDesc::targets に渡す）
    [[nodiscard]] virtual Format depthTargetFormat() const noexcept = 0;

    /// GPU メモリの使用量・使える量・確保に失敗した回数（#102、ADR-066）。待たない
    [[nodiscard]] virtual GpuMemoryStatus memoryStatus() const = 0;
};

} // namespace ppa3d::rhi
