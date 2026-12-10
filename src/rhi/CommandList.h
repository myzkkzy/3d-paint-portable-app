#pragma once

// 描画の命令を記録する窓口（#36、ADR-030）。FrameRecorder が 1 フレームの描画を記録するときに受け取る
//   描画先の開始・終了（dynamic rendering）と同期は呼び出し側（Surface・オフスクリーン）が行う。
//   無効・破棄済みのハンドルを渡したら、その命令は記録せずにログに出す。

#include "rhi/Handle.h"
#include "rhi/Types.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace ppa3d::rhi {

class CommandList
{
public:
    CommandList() = default;
    virtual ~CommandList() = default;

    CommandList(const CommandList&) = delete;
    CommandList& operator=(const CommandList&) = delete;
    CommandList(CommandList&&) = delete;
    CommandList& operator=(CommandList&&) = delete;

    virtual void setViewport(const Viewport& viewport) = 0;
    virtual void setScissor(const Rect2D& scissor) = 0;

    /// 後の bindBindGroup・pushConstants は、このパイプラインの並びで解釈する
    virtual void bindPipeline(PipelineHandle pipeline) = 0;
    /// set 番目に group を結び付ける（先に bindPipeline すること）
    virtual void bindBindGroup(std::uint32_t set, BindGroupHandle group) = 0;
    /// first_binding から順に頂点バッファを結び付ける（各バッファの先頭から）
    virtual void bindVertexBuffers(std::uint32_t first_binding,
                                   std::span<const BufferHandle> buffers)
        = 0;
    virtual void bindIndexBuffer(BufferHandle buffer, IndexType type) = 0;
    /// push constant を書く（先に bindPipeline すること）
    virtual void pushConstants(ShaderStage stages,
                               std::uint32_t offset,
                               std::span<const std::byte> data)
        = 0;

    virtual void draw(std::uint32_t vertex_count, std::uint32_t first_vertex) = 0;
    virtual void drawIndexed(std::uint32_t index_count,
                             std::uint32_t first_index,
                             std::int32_t vertex_offset)
        = 0;

    // テクスチャへの描画（FrameRecorder::recordOffscreen の中だけで使う。#81）

    /// desc.target の 0 段目への描画を始める。viewport と scissor は描画先の全体にする。
    /// 描画先にできないテクスチャ・描画中なら記録せずに false を返す（理由はログに出す）
    [[nodiscard]] virtual bool beginRendering(const TextureRenderDesc& desc) = 0;
    /// 描画を終え、描画先をシェーダーから読める状態にする
    virtual void endRendering() = 0;
    /// texture の 0 段目を縮小して、1 段目以降を作り直す（縮小コピー。コンピュートシェーダーは使わない）
    virtual void generateMipmaps(TextureHandle texture) = 0;
    /// copy.source の 0 段目を copy.destination の 0 段目に写す（同じ大きさ・形式。#82）。
    /// 描画中・合わないときは記録しない（理由はログに出す）
    virtual void copyTexture(const TextureCopy& copy) = 0;
    /// texture の 0 段目の regions の四角を、buffer の指定の位置に写す（Undo のタイル。#89、ADR-053）。
    /// texture は TextureUsage::TransferSource、buffer は BufferUsage::TransferSource か転送先にできるもの。
    /// 描画中・範囲外・空なら記録しない（理由はログに出す）
    virtual void copyTextureToBuffer(TextureHandle texture,
                                     BufferHandle buffer,
                                     std::span<const BufferTextureRegion> regions)
        = 0;
    /// buffer の指定の位置から、texture の 0 段目の regions の四角に写す（#89、ADR-053）。
    /// buffer は BufferUsage::TransferSource で作ったもの。描画中・範囲外・空なら記録しない（理由はログに出す）
    virtual void copyBufferToTexture(BufferHandle buffer,
                                     TextureHandle texture,
                                     std::span<const BufferTextureRegion> regions)
        = 0;
};

} // namespace ppa3d::rhi
