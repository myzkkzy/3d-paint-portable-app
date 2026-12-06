#include "core/Brush.h"

#include <glm/common.hpp>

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

namespace {

float clampUnit(float value, float fallback) noexcept
{
    return std::isnan(value) ? fallback : std::clamp(value, 0.0F, 1.0F);
}

} // namespace

float clampBrushOpacity(float opacity) noexcept
{
    return clampUnit(opacity, kDefaultBrushOpacity);
}

float clampBrushHardness(float hardness) noexcept
{
    return clampUnit(hardness, kDefaultBrushHardness);
}

float brushFalloff(float distance, float radius, float hardness) noexcept
{
    if (!(radius > 0.0F) || !(distance < radius)) {
        return 0.0F; // 円の外（NaN もここ）
    }
    const float ratio = std::max(distance, 0.0F) / radius;
    // 縁の 1 ピクセルはいつもぼかす
    const float edge = std::min(clampBrushHardness(hardness),
                                1.0F - (1.0F / std::max(radius, 1.0F)));
    if (ratio <= edge) {
        return 1.0F;
    }
    // GLSL の 1 − smoothstep(edge, 1, ratio) と同じ
    return 1.0F - glm::smoothstep(edge, 1.0F, ratio);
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
