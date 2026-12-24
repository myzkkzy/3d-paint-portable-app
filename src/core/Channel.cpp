#include "core/Channel.h"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <cstdint>
#include <string_view>

namespace ppa3d::core {

ChannelFormat channelFormat(Channel channel) noexcept
{
    switch (channel) {
    case Channel::BaseColor:
        return ChannelFormat::Rgba8Srgb;
    case Channel::Roughness:
    case Channel::Metallic:
        return ChannelFormat::Rg8Unorm;
    case Channel::Height:
        return ChannelFormat::Rg16Unorm;
    case Channel::Normal:
        return ChannelFormat::Rgba8Unorm;
    }
    return ChannelFormat::Rgba8Unorm;
}

std::uint32_t bytesPerTexel(ChannelFormat format) noexcept
{
    switch (format) {
    case ChannelFormat::Rgba8Srgb:
    case ChannelFormat::Rgba8Unorm:
    case ChannelFormat::Rg16Unorm:
        return 4;
    case ChannelFormat::Rg8Unorm:
        return 2;
    }
    return 4;
}

std::string_view channelName(Channel channel) noexcept
{
    switch (channel) {
    case Channel::BaseColor:
        return "baseColor";
    case Channel::Roughness:
        return "roughness";
    case Channel::Metallic:
        return "metallic";
    case Channel::Height:
        return "height";
    case Channel::Normal:
        return "normal";
    }
    return "unknown";
}

ChannelValues defaultChannelValues() noexcept
{
    // 白・中くらいのラフネス・非金属・高さは中央（上下どちらにも描ける）・平らな法線
    constexpr float kMiddle = 0.5F;
    ChannelValues values{};
    values.at(channelIndex(Channel::BaseColor)) = glm::vec4(1.0F);
    values.at(channelIndex(Channel::Roughness)) = glm::vec4(kMiddle, 0.0F, 0.0F, 1.0F);
    values.at(channelIndex(Channel::Metallic)) = glm::vec4(0.0F, 0.0F, 0.0F, 1.0F);
    values.at(channelIndex(Channel::Height)) = glm::vec4(kMiddle, 0.0F, 0.0F, 1.0F);
    values.at(channelIndex(Channel::Normal)) = glm::vec4(kMiddle, kMiddle, 1.0F, 1.0F);
    return values;
}

glm::vec3 packNormal(const glm::vec3& normal) noexcept
{
    constexpr float kMaxByte = 255.0F;
    constexpr float kZeroByte = 128.0F;
    return ((normal * (kMaxByte - kZeroByte)) + kZeroByte) / kMaxByte;
}

} // namespace ppa3d::core
