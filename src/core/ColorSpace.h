#pragma once

// sRGB とリニアの変換（IEC 61966-2-1。ADR-012）。shaders/include/color.glsl と同じ式
//   計算と合成はリニアで行い、利用者が見る・入力する色は sRGB で扱う

#include <glm/vec3.hpp>

namespace ppa3d::core {

/// sRGB（0〜1）→ リニア
[[nodiscard]] float srgbToLinear(float value) noexcept;
[[nodiscard]] glm::vec3 srgbToLinear(const glm::vec3& color) noexcept;

/// リニア（0〜1）→ sRGB
[[nodiscard]] float linearToSrgb(float value) noexcept;
[[nodiscard]] glm::vec3 linearToSrgb(const glm::vec3& color) noexcept;

} // namespace ppa3d::core
