#pragma once

// オフスクリーンに 1 フレームだけ描き、CPU に読み戻す（#28、ADR-021）
//   テスト専用。fence で GPU を待ってから読む（同期の読み戻し）ので、アプリ本体では使わない。
//   描く中身は Surface と同じ rhi::FrameRecorder（ADR-019、ADR-030）で、描画先だけを画面から画像に替える。

#include "core/Brush.h"
#include "core/Camera.h"
#include "render/Image.h"
#include "rhi/Surface.h"
#include "rhi/vulkan/DepthBuffer.h"
#include "rhi/vulkan/Vma.h"

#include <volk.h>

#include <cstdint>
#include <optional>

namespace ppa3d::rhi {
class FrameRecorder;
} // namespace ppa3d::rhi

namespace ppa3d::rhi::vk {
class Device;
} // namespace ppa3d::rhi::vk

namespace ppa3d::test {

struct OffscreenDesc
{
    std::uint32_t width = 256;
    std::uint32_t height = 256;
    /// 画面（swapchain）と同じく sRGB の形式に書き込む（ADR-012）。読み戻しは RGBA8 なので 4 バイトの形式だけ
    VkFormat format = VK_FORMAT_R8G8B8A8_SRGB;
};

/// 描画先の画像と読み戻し用のバッファを持つ（RAII）。Device より先に破棄すること
class OffscreenRenderer
{
public:
    /// 作れなかったら std::runtime_error を投げる
    OffscreenRenderer(const rhi::vk::Device& device, const OffscreenDesc& desc);
    ~OffscreenRenderer();

    OffscreenRenderer(const OffscreenRenderer&) = delete;
    OffscreenRenderer& operator=(const OffscreenRenderer&) = delete;
    OffscreenRenderer(OffscreenRenderer&&) = delete;
    OffscreenRenderer& operator=(OffscreenRenderer&&) = delete;

    /// clear_color（リニア）と深度（reverse-Z の 0）でクリアしてから recorder で描き、GPU の完了を待って読み戻す。
    /// brush_cursor はブラシカーソル（#80。描画先の物理ピクセル）、stroke はこのフレームで塗るストローク（#82）、
    /// display_channel は 1 チャンネルだけを表示するときのチャンネル（#105）、
    /// environment_rotation は環境光（HDRI）を縦の軸のまわりに回す角度（ラジアン。#107）。
    /// recorder.prepare に描画先の形式（色と、Device::depthFormat() の深度）を渡してから記録する。失敗したら std::runtime_error を投げる
    [[nodiscard]] Image render(rhi::FrameRecorder& recorder,
                               const rhi::Color& clear_color,
                               const core::Camera& camera = core::Camera{},
                               const std::optional<core::BrushCursor>& brush_cursor = std::nullopt,
                               const std::optional<core::StrokeFrame>& stroke = std::nullopt,
                               const std::optional<core::Channel>& display_channel = std::nullopt,
                               float environment_rotation = 0.0F);

private:
    void destroy() noexcept;
    void record(rhi::FrameRecorder& recorder,
                const rhi::Color& clear_color,
                const core::Camera& camera,
                const std::optional<core::BrushCursor>& brush_cursor,
                const std::optional<core::StrokeFrame>& stroke,
                const std::optional<core::Channel>& display_channel,
                float environment_rotation) const;

    const rhi::vk::Device* m_device = nullptr;
    OffscreenDesc m_desc;
    // 描画先
    VkImage m_image = VK_NULL_HANDLE;
    VmaAllocation m_imageAllocation = nullptr;
    VkImageView m_imageView = VK_NULL_HANDLE;
    // 深度（画面と同じく描画先と同じ大きさ。#30）
    std::optional<rhi::vk::DepthBuffer> m_depth;
    // 読み戻し先（CPU から読める）
    VkBuffer m_buffer = VK_NULL_HANDLE;
    VmaAllocation m_bufferAllocation = nullptr;
    // 記録と送信
    VkCommandPool m_commandPool = VK_NULL_HANDLE;
    VkCommandBuffer m_commandBuffer = VK_NULL_HANDLE;
    VkFence m_fence = VK_NULL_HANDLE;
};

} // namespace ppa3d::test
