#include "core/Lighting.h"

#include <glm/common.hpp>
#include <glm/ext/scalar_constants.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ppa3d::core {

namespace {

/// 一様な環境の画像の大きさ（ミップマップを作れるよう 1×1 にはしない）
constexpr std::uint32_t kUniformWidth = 8;
constexpr std::uint32_t kUniformHeight = 4;

// Khronos PBR Neutral の定数（https://github.com/KhronosGroup/ToneMapping の仕様）
/// これより明るい所を 1 に寄せ始める
constexpr float kStartCompression = 0.8F - 0.04F;
/// 寄せた分だけ白へ寄せる割合
constexpr float kDesaturation = 0.15F;
/// 暗い所を下げる量の上限と、それを使い始める明るさ
constexpr float kMaxOffset = 0.04F;
constexpr float kOffsetKnee = 0.08F;
constexpr float kOffsetCurve = 6.25F;

} // namespace

bool isValid(const EnvironmentImage& image) noexcept
{
    return image.width > 0 && image.height > 0
           && image.pixels.size() == static_cast<std::size_t>(image.width) * image.height;
}

EnvironmentImage makeUniformEnvironment(const glm::vec3& radiance)
{
    return EnvironmentImage{.width = kUniformWidth,
                            .height = kUniformHeight,
                            .pixels = std::vector<glm::vec3>(static_cast<std::size_t>(kUniformWidth)
                                                                 * kUniformHeight,
                                                             radiance)};
}

float wrapEnvironmentRotation(float radians) noexcept
{
    constexpr auto kPi = glm::pi<float>();
    constexpr float kTwoPi = 2.0F * kPi;
    float wrapped = std::fmod(radians + kPi, kTwoPi);
    if (wrapped <= 0.0F) {
        wrapped += kTwoPi;
    }
    return wrapped - kPi;
}

glm::vec2 environmentUv(const glm::vec3& direction, float rotation)
{
    constexpr auto kPi = glm::pi<float>();
    // 縦の軸のまわりに −rotation 回す（環境を rotation 回すのと同じ）
    const float cosine = std::cos(rotation);
    const float sine = std::sin(rotation);
    const float x_env = (cosine * direction.x) - (sine * direction.z);
    const float z_env = (sine * direction.x) + (cosine * direction.z);
    const float u_coord = (std::atan2(x_env, -z_env) / (2.0F * kPi)) + 0.5F;
    const float v_coord = std::acos(std::clamp(direction.y, -1.0F, 1.0F)) / kPi;
    return {u_coord, v_coord};
}

glm::vec3 toneMapPbrNeutral(const glm::vec3& color)
{
    const float darkest = std::min({color.r, color.g, color.b});
    const float offset = darkest < kOffsetKnee ? darkest - (kOffsetCurve * darkest * darkest)
                                               : kMaxOffset;
    glm::vec3 result = color - offset;
    const float peak = std::max({result.r, result.g, result.b});
    if (peak < kStartCompression) {
        return result;
    }
    constexpr float kRange = 1.0F - kStartCompression;
    const float new_peak = 1.0F - (kRange * kRange / (peak + kRange - kStartCompression));
    result *= new_peak / peak;
    const float whiten = 1.0F - (1.0F / ((kDesaturation * (peak - new_peak)) + 1.0F));
    return glm::mix(result, glm::vec3(new_peak), whiten);
}

} // namespace ppa3d::core
