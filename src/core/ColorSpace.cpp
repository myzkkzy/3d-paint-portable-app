#include "core/ColorSpace.h"

#include <glm/vec3.hpp>

#include <cmath>

namespace ppa3d::core {

namespace {

constexpr float kSrgbThreshold = 0.04045F;
constexpr float kLinearThreshold = 0.0031308F;
constexpr float kLinearScale = 12.92F;
constexpr float kOffset = 0.055F;
constexpr float kGamma = 2.4F;

} // namespace

float srgbToLinear(float value) noexcept
{
    return value <= kSrgbThreshold ? value / kLinearScale
                                   : std::pow((value + kOffset) / (1.0F + kOffset), kGamma);
}

glm::vec3 srgbToLinear(const glm::vec3& color) noexcept
{
    return {srgbToLinear(color.r), srgbToLinear(color.g), srgbToLinear(color.b)};
}

float linearToSrgb(float value) noexcept
{
    return value <= kLinearThreshold
               ? value * kLinearScale
               : ((1.0F + kOffset) * std::pow(value, 1.0F / kGamma)) - kOffset;
}

glm::vec3 linearToSrgb(const glm::vec3& color) noexcept
{
    return {linearToSrgb(color.r), linearToSrgb(color.g), linearToSrgb(color.b)};
}

} // namespace ppa3d::core
