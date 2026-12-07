#include "core/StrokeInterpolator.h"

#include "core/Brush.h"
#include "core/StrokeSample.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

namespace ppa3d::core {

float brushStampSpacing(float radius) noexcept
{
    // 引数の順に意味がある：radius が NaN なら下限になる
    return std::max(kMinBrushStampSpacing, radius * kBrushStampSpacing);
}

BrushStamp StrokeInterpolator::begin(const StrokeSample& sample, float radius) noexcept
{
    m_position = sample.pos;
    m_radius = radius;
    m_travelled = 0.0F;
    return BrushStamp{.center = m_position, .radius = m_radius};
}

std::vector<BrushStamp> StrokeInterpolator::moveTo(const StrokeSample& sample)
{
    const float length = glm::distance(m_position, sample.pos);
    if (!std::isfinite(length) || length <= 0.0F) {
        return {};
    }
    const float spacing = brushStampSpacing(m_radius);
    // 前の入力から、次のスタンプまでの道のり
    const float first = spacing - m_travelled;
    std::vector<BrushStamp> stamps;
    if (length < first) {
        m_travelled += length;
    } else {
        const auto count = static_cast<std::size_t>((length - first) / spacing) + 1;
        const glm::vec2 direction = (sample.pos - m_position) / length;
        stamps.reserve(count);
        float along = first;
        for (std::size_t i = 0; i < count; ++i) {
            along = first + (spacing * static_cast<float>(i)); // 足し続けると誤差がたまる
            stamps.push_back(
                BrushStamp{.center = m_position + (direction * along), .radius = m_radius});
        }
        m_travelled = std::max(length - along, 0.0F);
    }
    m_position = sample.pos;
    return stamps;
}

std::optional<BrushStamp> StrokeInterpolator::finish() noexcept
{
    if (m_travelled <= 0.0F) {
        return std::nullopt;
    }
    m_travelled = 0.0F;
    return BrushStamp{.center = m_position, .radius = m_radius};
}

} // namespace ppa3d::core
