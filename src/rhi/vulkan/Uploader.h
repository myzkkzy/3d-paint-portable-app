#pragma once

// CPU のデータを GPU のバッファ・テクスチャに送る（#29、ADR-023）
//   - Buffer：CPU から直接書けるメモリなら書き込むだけ（ステージングを省く）。そうでなければステージングから写す
//   - Texture：いつもステージングから 0 段目に写し、全段を SHADER_READ_ONLY_OPTIMAL にする
//   送ったら fence で完了を待ち、ステージングバッファをすぐ解放する。
//   モデルを読み込むときに使うもので、毎フレームの更新には使わない。

#include <volk.h>

#include <cstddef>
#include <optional>
#include <span>

namespace ppa3d::rhi::vk {

class Buffer;
class Device;
class Texture;

/// 転送用の command pool・command buffer・fence を持つ（RAII。ムーブだけできる）。
/// Device より先に破棄すること。描画と同じ queue を使うので、描画と同じスレッドから呼ぶこと
class Uploader
{
public:
    /// 作れなければ std::nullopt（理由はログに出す）
    [[nodiscard]] static std::optional<Uploader> create(const Device& device);

    ~Uploader();

    Uploader(const Uploader&) = delete;
    Uploader& operator=(const Uploader&) = delete;
    Uploader(Uploader&& other) noexcept;
    Uploader& operator=(Uploader&& other) noexcept;

    /// data を dst の offset バイト目から書き込み、GPU の完了を待つ。
    /// GPU が dst を使っている間に呼ばないこと。範囲外・空のデータ・転送の失敗は false（理由はログに出す）
    [[nodiscard]] bool upload(const Buffer& dst,
                              std::span<const std::byte> data,
                              VkDeviceSize offset = 0);

    /// data（行の隙間なしに並べた全体。Texture::byteSize() バイト）を dst に写し、GPU の完了を待つ。
    /// 前の中身は捨てる。GPU が dst を使っている間に呼ばないこと。大きさの違い・転送の失敗は false
    [[nodiscard]] bool upload(const Texture& dst, std::span<const std::byte> data);
    /// dst のミップマップの全段を透明な黒で塗りつぶし、シェーダーから読める layout にして、GPU の完了を待つ。
    /// テクスチャを作った直後に使う（#81）。転送の失敗は false
    [[nodiscard]] bool clear(const Texture& dst);

private:
    Uploader() = default;
    void reset() noexcept;

    /// record で記録した転送を送り、完了を待つ
    template<class Record>
    [[nodiscard]] bool submit(Record record);

    const Device* m_device = nullptr;
    VkCommandPool m_commandPool = VK_NULL_HANDLE;
    VkCommandBuffer m_commandBuffer = VK_NULL_HANDLE;
    VkFence m_fence = VK_NULL_HANDLE;
};

} // namespace ppa3d::rhi::vk
