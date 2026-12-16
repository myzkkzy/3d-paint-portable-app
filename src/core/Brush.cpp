#include "core/Brush.h"

#include "core/Channel.h"

#include <glm/common.hpp>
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

bool isPaintableChannel(Channel channel) noexcept
{
    return channel != Channel::Normal;
}

std::vector<ChannelPaint> channelPaints(const PaintChannels& channels, const glm::vec3& color)
{
    std::vector<ChannelPaint> paints;
    for (const Channel channel : kChannels) {
        const std::size_t index = channelIndex(channel);
        if (!channels.enabled.at(index) || !isPaintableChannel(channel)) {
            continue;
        }
        const glm::vec4 value = channel == Channel::BaseColor
                                    ? glm::vec4(color, 1.0F)
                                    : glm::vec4(glm::vec3(channels.values.at(index)), 1.0F);
        paints.push_back(ChannelPaint{.channel = channel, .value = value});
    }
    return paints;
}

PaintChannels clampPaintChannels(const PaintChannels& channels) noexcept
{
    const PaintChannels defaults;
    PaintChannels clamped;
    for (const Channel channel : kChannels) {
        const std::size_t index = channelIndex(channel);
        clamped.enabled.at(index) = channels.enabled.at(index) && isPaintableChannel(channel);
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
