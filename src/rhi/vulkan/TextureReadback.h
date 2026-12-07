#pragma once

// GPU のテクスチャを、待たずに CPU へ読み戻す（#86、ADR-048）
//   送るだけで戻り、終わったかは fence を見て調べる。書き出し・保存に使う。
//   1 回の読み戻しごとに作り、読んだら破棄する（読み戻し用のメモリを持ち続けないため）。

#include "rhi/Types.h"
#include "rhi/vulkan/Vma.h"

#include <volk.h>

#include <cstddef>
#include <memory>
#include <span>

namespace ppa3d::rhi::vk {

class Device;
class Texture;

/// 読み戻し 1 回分の command pool・fence・CPU から読めるバッファ（RAII）。
/// Device より先に破棄すること。描画と同じ queue を使うので、描画と同じスレッドから呼ぶこと
class TextureReadback
{
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// source の 0 段目の全体を写す命令を送り、完了を待たずに戻る。先に送った描画の結果が写る。
    /// source は色の形式で、転送元（TRANSFER_SRC）にできること。完了するまで source を破棄しないこと。
    /// 送れなければ nullptr（理由はログに出す）
    [[nodiscard]] static std::unique_ptr<TextureReadback> begin(const Device& device,
                                                                const Texture& source);

    TextureReadback(Key /*key*/, const Device& device)
        : m_device(&device)
    {}
    /// まだ終わっていなければ、GPU の完了を待ってから破棄する
    ~TextureReadback();

    TextureReadback(const TextureReadback&) = delete;
    TextureReadback& operator=(const TextureReadback&) = delete;
    TextureReadback(TextureReadback&&) = delete;
    TextureReadback& operator=(TextureReadback&&) = delete;

    /// 終わったか（待たない）
    [[nodiscard]] ReadbackStatus status() const;
    /// 読んだ中身を out に写す（行の隙間なし）。終わっていない・大きさが違えば false（理由はログに出す）
    [[nodiscard]] bool copyTo(std::span<std::byte> out) const;

private:
    [[nodiscard]] VkResult createObjects(VkDeviceSize size);
    [[nodiscard]] VkResult submitCopy(const Texture& source);

    const Device* m_device;
    VkBuffer m_buffer = VK_NULL_HANDLE;
    VmaAllocation m_allocation = nullptr;
    VkDeviceSize m_size = 0;
    VkCommandPool m_commandPool = VK_NULL_HANDLE;
    VkCommandBuffer m_commandBuffer = VK_NULL_HANDLE;
    VkFence m_fence = VK_NULL_HANDLE;
    bool m_submitted = false;
};

} // namespace ppa3d::rhi::vk
