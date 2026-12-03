#pragma once

// Surface が描く中身（#27、ADR-019）
//   Surface は表示先（swapchain・同期・レイアウトの移行・クリア・dynamic rendering の開始と終了）を受け持ち、
//   その内側で何を描くかをこれに任せる。オフスクリーンの描画先（#28）でも同じものを使う。

#include "core/Camera.h"

#include <volk.h>

#include <cstdint>

namespace ppa3d::rhi::vk {

/// 描画先の形式（pipeline は描画先の形式に合わせて作る）
struct RenderTargetFormats
{
    VkFormat color = VK_FORMAT_UNDEFINED;
    /// 深度の形式（#30、ADR-024）。深度バッファを付けないなら VK_FORMAT_UNDEFINED
    VkFormat depth = VK_FORMAT_UNDEFINED;

    friend bool operator==(const RenderTargetFormats&, const RenderTargetFormats&) = default;
};

/// record に渡す、記録中のフレームの情報（#31）
struct FrameContext
{
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    /// 描画先の大きさ
    VkExtent2D extent{};
    /// frames-in-flight のうちのどのフレームか（0 〜 kFramesInFlight − 1）。
    /// フレームごとに持つもの（UBO など）を選ぶのに使う。前回このフレームで送った GPU の処理は、
    /// record が呼ばれる前に終わっている（呼び出し側が fence で待つ）ので、そのフレームの UBO は書き換えてよい
    std::uint32_t frameIndex = 0;
    /// 描くときのカメラ（#33。rhi::FrameDesc から渡す）
    core::Camera camera;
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

    /// 描画先の形式（色・深度）に合わせて準備する（pipeline を作る）。描画先を作るたびに呼ばれる。
    /// GPU が前の形式のものを使っていない（呼び出し側が待った）ときに呼ぶこと。
    /// 失敗したら false を返す（理由はログに出す）
    [[nodiscard]] virtual bool prepare(const RenderTargetFormats& formats) = 0;

    /// dynamic rendering の内側で描画を記録する。viewport と scissor もここで設定する。
    /// フレームごとの UBO の書き換えもここで行う（そのため const ではない）
    virtual void record(const FrameContext& frame) = 0;
};

} // namespace ppa3d::rhi::vk
