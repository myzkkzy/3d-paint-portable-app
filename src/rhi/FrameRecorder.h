#pragma once

// Surface が描く中身（#27、ADR-019、ADR-030）
//   Surface は表示先（swapchain・同期・レイアウトの移行・クリア・dynamic rendering の開始と終了）を受け持ち、
//   その内側で何を描くかをこれに任せる。オフスクリーンの描画先（#28）でも同じものを使う。
//   描く中身（render）は rhi の抽象（CommandList・Device）だけで書く（#36）。

#include "core/Brush.h"
#include "core/Camera.h"
#include "core/Channel.h"
#include "rhi/Types.h"

#include <cstdint>
#include <optional>

namespace ppa3d::rhi {

class CommandList;

/// record に渡す、記録中のフレームの情報（#31）
struct FrameContext
{
    /// 描画先の大きさ
    Extent2D extent;
    /// frames-in-flight のうちのどのフレームか（0 〜 kFramesInFlight − 1）。
    /// フレームごとに持つもの（UBO など）を選ぶのに使う。前回このフレームで送った GPU の処理は、
    /// record が呼ばれる前に終わっている（呼び出し側が fence で待つ）ので、そのフレームの UBO は書き換えてよい
    std::uint32_t frameIndex = 0;
    /// 描くときのカメラ（#33。rhi::FrameDesc から渡す）
    core::Camera camera;
    /// ブラシカーソル（#80、ADR-042。物理ピクセル）。モデルの上にマウスが無ければ空
    std::optional<core::BrushCursor> brushCursor;
    /// このフレームで塗るストローク（#82、ADR-044）。塗らなければ空。recordOffscreen で塗る
    std::optional<core::StrokeFrame> stroke;
    /// 1 チャンネルだけを表示するなら、そのチャンネル（#105、ADR-071）。空ならマテリアルの表示
    std::optional<core::Channel> displayChannel;
    /// 環境光（HDRI）を縦の軸のまわりに回す角度（ラジアン。#107、ADR-073）
    float environmentRotation = 0.0F;
};

/// dynamic rendering の内側の描画を記録する（描く中身）。
/// 使う Surface より長く生かすこと（Surface は所有しない）
class FrameRecorder
{
public:
    FrameRecorder() = default;
    virtual ~FrameRecorder() = default;

    FrameRecorder(const FrameRecorder&) = delete;
    FrameRecorder& operator=(const FrameRecorder&) = delete;
    FrameRecorder(FrameRecorder&&) = delete;
    FrameRecorder& operator=(FrameRecorder&&) = delete;

    /// 画面への描画を始める前に、テクスチャへの描画（合成など。#81）を記録する。
    /// CommandList::beginRendering〜endRendering と generateMipmaps だけを使う。既定は何もしない
    virtual void recordOffscreen(CommandList& commands, const FrameContext& frame)
    {
        static_cast<void>(commands);
        static_cast<void>(frame);
    }

    /// 描画先の形式（色・深度）に合わせて準備する（pipeline を作る）。描画先を作るたびに呼ばれる。
    /// GPU が前の形式のものを使っていない（呼び出し側が待った）ときに呼ぶこと。
    /// 失敗したら false を返す（理由はログに出す）
    [[nodiscard]] virtual bool prepare(const RenderTargetFormats& formats) = 0;

    /// dynamic rendering の内側で、commands に描画を記録する。viewport と scissor もここで設定する。
    /// フレームごとの UBO の書き換えもここで行う（そのため const ではない）
    virtual void record(CommandList& commands, const FrameContext& frame) = 0;
};

} // namespace ppa3d::rhi
