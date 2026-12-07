#pragma once

// ストロークの入力を一定間隔のスタンプに補間する（#83、ADR-045）
//   マウスの入力は飛び飛びに来るので、入力の位置をつないだ折れ線の上に、道のりで一定間隔にスタンプを並べる。
//   間隔はブラシの半径に対する割合で決める。入力の間隔（マウスの速さ）が変わっても、並び方は変わらない

#include "core/Brush.h"
#include "core/StrokeSample.h"

#include <glm/vec2.hpp>

#include <optional>
#include <vector>

namespace ppa3d::core {

/// スタンプの間隔（ブラシの半径に対する割合）
constexpr float kBrushStampSpacing = 0.25F;
/// スタンプの間隔の下限（ピクセル）。小さいブラシでスタンプが増えすぎないようにする
constexpr float kMinBrushStampSpacing = 1.0F;

/// 半径 radius のブラシのスタンプの間隔（radius と同じ単位のピクセル）
[[nodiscard]] float brushStampSpacing(float radius) noexcept;

/// 1 回のストロークの補間。begin → moveTo（何度でも）→ finish の順に呼ぶ。
/// 位置と半径は、スタンプと同じ物理ピクセルで渡す
class StrokeInterpolator
{
public:
    /// sample の位置からストロークを始める。最初のスタンプ（始点）を返す
    [[nodiscard]] BrushStamp begin(const StrokeSample& sample, float radius) noexcept;

    /// 前の入力から sample まで動いた分のスタンプ（古い順）。前のスタンプから間隔に届かなければ空で、
    /// 進んだ道のりは次に持ち越す。位置が有限でない入力は無視する
    [[nodiscard]] std::vector<BrushStamp> moveTo(const StrokeSample& sample);

    /// ストロークを終える。最後の入力の位置にまだ当てていなければ、そこに当てるスタンプを返す
    /// （間隔の端数で、離した所まで届かないのを防ぐ）
    [[nodiscard]] std::optional<BrushStamp> finish() noexcept;

private:
    /// 前の入力の位置
    glm::vec2 m_position{0.0F};
    float m_radius = kDefaultBrushRadius;
    /// 前のスタンプから m_position までの道のり（間隔より短い）
    float m_travelled = 0.0F;
};

} // namespace ppa3d::core
