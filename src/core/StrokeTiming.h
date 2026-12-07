#pragma once

// ストロークの応答性の計測（#87、N-08、ADR-049）
//   1 回のストロークで描いたフレームごとに、入力を受けてから GPU の処理が終わるまでの遅延・フレームの間隔・
//   CPU の時間・GPU の時間を集め、ストロークの終わりに中央値・95 パーセンタイル・最大にまとめる

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ppa3d::core {

using TimingClock = std::chrono::steady_clock;

/// 測った値のまとめ（ミリ秒）。1 つも無ければすべて 0
struct TimingSummary
{
    std::size_t count = 0;
    double median = 0.0;
    double p95 = 0.0; ///< 95 パーセンタイル（全体の 95% がこの値以下）
    double max = 0.0;
};

/// values（ミリ秒）をまとめる。中央値と 95 パーセンタイルは、実際に測った値から選ぶ（最近順位法）
[[nodiscard]] TimingSummary summarizeTimings(std::vector<double> values);

/// 1 回のストロークの計測結果（ミリ秒）
struct StrokeTimingReport
{
    std::size_t stamps = 0;
    /// 入力を受けてから、それを描いた GPU の処理が終わるまで。1 フレームに複数の入力があれば、いちばん古い入力から測る
    TimingSummary latency;
    /// 最初のフレームの遅延（深度パスとマスクの消去を含む）。測れなければ空
    std::optional<double> firstLatency;
    /// 続けて描いたフレームの、描き始めから次の描き始めまで
    TimingSummary interval;
    /// 1 フレームを描く関数にかかった時間（GPU の前の処理や垂直同期を待つ時間を含む）
    TimingSummary cpu;
    /// GPU の処理の始めから終わりまで
    TimingSummary gpu;
};

/// ログに出す 1 行（英語）
[[nodiscard]] std::string describe(const StrokeTimingReport& report);

/// 1 回のストロークの計測。時刻は呼び出し側が渡す
class StrokeTiming
{
public:
    /// スタンプを生んだ入力を受けた（次のフレームに載る）
    void addInput(TimingClock::time_point received, std::size_t stamps);

    /// ここまでの入力を載せたフレームを描き始める。timing_id はフレームごとに違う値
    void beginFrame(std::uint64_t timing_id, TimingClock::time_point now);
    /// timing_id のフレームを描く関数から戻った。presented が false なら（描けなかった）、そのフレームは数えない
    void endFrame(std::uint64_t timing_id, TimingClock::time_point now, bool presented);
    /// timing_id のフレームの GPU の処理が finished に終わった。知らない番号（前のストロークなど）は無視する
    void addGpuResult(std::uint64_t timing_id, TimingClock::time_point finished, double gpu_ms);

    /// GPU の結果を待っているフレームがあるか
    [[nodiscard]] bool isWaitingForGpu() const noexcept { return !m_pending.empty(); }

    /// ここまでの計測結果
    [[nodiscard]] StrokeTimingReport report() const;

private:
    struct PendingFrame
    {
        TimingClock::time_point started;
        /// 載せた入力のうち、いちばん古いもの（入力の無いフレームでは空）
        std::optional<TimingClock::time_point> oldestInput;
        bool first = false;
    };

    std::size_t m_stamps = 0;
    std::optional<TimingClock::time_point> m_oldestInput;
    std::optional<TimingClock::time_point> m_previousFrame;
    std::map<std::uint64_t, PendingFrame> m_pending;
    std::optional<double> m_firstLatency;
    std::vector<double> m_latencies;
    std::vector<double> m_intervals;
    std::vector<double> m_cpuTimes;
    std::vector<double> m_gpuTimes;
};

} // namespace ppa3d::core
