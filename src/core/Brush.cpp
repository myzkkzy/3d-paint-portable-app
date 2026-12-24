#include "core/Brush.h"

#include "core/Channel.h"

#include <glm/common.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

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

glm::vec3 tangentNormal(const NormalDirection& normal) noexcept
{
    const float direction = glm::radians(normal.direction);
    const float tilt = glm::radians(normal.tilt);
    return {std::sin(tilt) * std::cos(direction),
            std::sin(tilt) * std::sin(direction),
            std::cos(tilt)};
}

namespace {

/// channel に塗る値（ChannelPaint::value の形）
glm::vec4 paintValue(Channel channel, const PaintChannels& channels, const glm::vec3& color)
{
    if (channel == Channel::BaseColor) {
        return {color, 1.0F};
    }
    if (channel == Channel::Normal) {
        return {packNormal(tangentNormal(channels.normal)), 1.0F};
    }
    return {glm::vec3(channels.values.at(channelIndex(channel))), 1.0F};
}

NormalDirection clampNormalDirection(const NormalDirection& normal) noexcept
{
    NormalDirection clamped;
    if (std::isfinite(normal.direction)) {
        const float turned = std::fmod(normal.direction, kFullTurnDegrees);
        clamped.direction = turned < 0.0F ? turned + kFullTurnDegrees : turned;
    }
    if (!std::isnan(normal.tilt)) {
        clamped.tilt = std::clamp(normal.tilt, 0.0F, kMaxNormalTilt);
    }
    return clamped;
}

} // namespace

std::vector<ChannelPaint> channelPaints(const PaintChannels& channels, const glm::vec3& color)
{
    std::vector<ChannelPaint> paints;
    for (const Channel channel : kChannels) {
        if (channels.enabled.at(channelIndex(channel))) {
            paints.push_back(
                ChannelPaint{.channel = channel, .value = paintValue(channel, channels, color)});
        }
    }
    return paints;
}

PaintChannels clampPaintChannels(const PaintChannels& channels) noexcept
{
    const PaintChannels defaults;
    PaintChannels clamped;
    clamped.enabled = channels.enabled;
    clamped.normal = clampNormalDirection(channels.normal);
    for (const Channel channel : kChannels) {
        const std::size_t index = channelIndex(channel);
        clamped.values.at(index) = clampUnit(channels.values.at(index), defaults.values.at(index));
    }
    return clamped;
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

std::optional<ScreenRect> stampBounds(std::span<const BrushStamp> stamps,
                                      const glm::vec2& extent) noexcept
{
    // 切り口がちょうど円の縁に重ならないようにする余裕
    constexpr float kMargin = 1.0F;
    if (stamps.empty()) {
        return std::nullopt;
    }
    const BrushStamp& first = stamps.front();
    ScreenRect rect{.min = first.center - first.radius, .max = first.center + first.radius};
    for (const BrushStamp& stamp : stamps.subspan(1)) {
        rect.min = glm::min(rect.min, stamp.center - stamp.radius);
        rect.max = glm::max(rect.max, stamp.center + stamp.radius);
    }
    // 画面の外には塗らないので、画面（と余裕）の中だけにする
    rect.min = glm::max(rect.min, glm::vec2(0.0F));
    rect.max = glm::min(rect.max, extent);
    if (rect.max.x <= rect.min.x || rect.max.y <= rect.min.y) {
        return std::nullopt;
    }
    rect.min -= kMargin;
    rect.max += kMargin;
    return rect;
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
