#include "core/Brush.h"

#include <algorithm>
#include <cmath>

namespace ppa3d::core {

float clampBrushRadius(float radius) noexcept
{
    if (std::isnan(radius)) {
        return kDefaultBrushRadius;
    }
    return std::clamp(radius, kMinBrushRadius, kMaxBrushRadius);
}

float stepBrushRadius(const Brush& brush, int steps) noexcept
{
    // 最小から最大まででも 30 段ほどなので、それより多い段数は同じ結果になる
    constexpr int kMaxSteps = 64;
    const int count = std::clamp(steps, -kMaxSteps, kMaxSteps);
    float result = clampBrushRadius(brush.radius);
    for (int step = 0; step < std::abs(count); ++step) {
        const float scaled = steps > 0 ? result * kBrushRadiusStep : result / kBrushRadiusStep;
        float next = std::round(scaled);
        if (next == result) {
            next = steps > 0 ? result + 1.0F : result - 1.0F; // 小さいときも 1 ピクセルは変える
        }
        result = clampBrushRadius(next);
    }
    return result;
}

} // namespace ppa3d::core
