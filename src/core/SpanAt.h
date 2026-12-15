#pragma once

#include <cstddef>
#include <span>
#include <stdexcept>

namespace ppa3d::core {

/// std::span の要素を、添字の範囲を確かめてから返す（範囲外なら std::out_of_range）。
/// std::vector の at() にあたる。std::span の at() は C++26 で入るので、それまでの代わり（#220）
template<typename T, std::size_t Extent>
[[nodiscard]] constexpr T& spanAt(std::span<T, Extent> values, std::size_t index)
{
    if (index >= values.size()) {
        throw std::out_of_range("span index out of range");
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-avoid-unchecked-container-access): 上で範囲を確かめた
    return values[index];
}

} // namespace ppa3d::core
