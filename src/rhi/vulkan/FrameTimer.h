#pragma once

// フレームごとの GPU の処理時間と、終わった時刻を測る（#87、ADR-049）
//   command buffer の始めと終わりに timestamp を書き、fence の完了を確かめてから読む（GPU を待たない）。
//   GPU の時計の値は VK_KHR_calibrated_timestamps（無ければ VK_EXT_）で CPU の時計に直す

#include "rhi/Surface.h"
#include "rhi/Types.h"

#include <volk.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>

namespace ppa3d::rhi::vk {

class Device;

/// timestamp の query pool を持つ（RAII）。Device より先に、GPU の処理が終わってから破棄する
class FrameTimer
{
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// device が計測を有効にして作られていなければ nullptr。作れなかったときも nullptr（理由はログに出す）
    [[nodiscard]] static std::unique_ptr<FrameTimer> create(const Device& device);

    FrameTimer(Key /*key*/, const Device& device)
        : m_device(&device)
    {}
    ~FrameTimer();

    FrameTimer(const FrameTimer&) = delete;
    FrameTimer& operator=(const FrameTimer&) = delete;
    FrameTimer(FrameTimer&&) = delete;
    FrameTimer& operator=(FrameTimer&&) = delete;

    /// command buffer の最初に記録する（rendering の外）
    void recordBegin(VkCommandBuffer command_buffer, std::uint32_t frame_index) const;
    /// command buffer の最後に記録する（rendering の外）
    void recordEnd(VkCommandBuffer command_buffer, std::uint32_t frame_index) const;
    /// 記録した command buffer を送った。timing_id は結果に付ける番号
    void submitted(std::uint32_t frame_index, std::uint64_t timing_id);

    /// 送ったフレームの結果。frame_index の fence の完了を確かめてから呼ぶ。測っていない・読み終えたなら空
    [[nodiscard]] std::optional<rhi::FrameTiming> take(std::uint32_t frame_index);

private:
    const Device* m_device = nullptr;
    VkQueryPool m_queryPool = VK_NULL_HANDLE;
    /// timestamp の 1 目盛りの長さ（ナノ秒）
    double m_period = 0.0;
    /// timestamp の有効な桁（Intel では 36 bit。上の桁は無視し、1 周しても差は正しく求まる）
    std::uint64_t m_mask = 0;
    std::array<std::optional<std::uint64_t>, kFramesInFlight> m_submitted{};
};

} // namespace ppa3d::rhi::vk
