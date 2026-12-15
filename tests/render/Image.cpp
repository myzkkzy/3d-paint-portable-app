#include "render/Image.h"

#include "core/SpanAt.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <vector>

// stb の実装は StbImage.c と src/io/StbImageWrite.c でビルドする（C。clang-tidy の対象から外すため）
#include <stb_image.h>
#include <stb_image_write.h>

namespace ppa3d::test {

namespace {

constexpr int kChannels = 4;

/// stbi_write_png_to_func の書き出し先（std::vector<std::uint8_t> に足す）。引数は stb の決まった形
void appendBytes(void* context, void* data, int size) // NOLINT(bugprone-easily-swappable-parameters)
{
    auto* bytes = static_cast<std::vector<std::uint8_t>*>(context);
    const std::span<const std::uint8_t> chunk(static_cast<const std::uint8_t*>(data),
                                              static_cast<std::size_t>(size));
    bytes->insert(bytes->end(), chunk.begin(), chunk.end());
}

/// 期待の画像の画素を、差分画像の背景（暗い灰色）にする
std::uint8_t dimmedGray(std::span<const std::uint8_t> pixel)
{
    constexpr int kDim = 3; // 赤の印が目立つよう、明るさを 1/3 にする
    const int sum = ppa3d::core::spanAt(pixel, 0) + ppa3d::core::spanAt(pixel, 1)
                    + ppa3d::core::spanAt(pixel, 2);
    return static_cast<std::uint8_t>(sum / 3 / kDim);
}

} // namespace

std::optional<Image> loadPng(const std::filesystem::path& path)
{
    // stb にパスを渡すと Windows で日本語のパスを読めないので、バイト列を読んでから渡す
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return std::nullopt;
    }
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file),
                                          std::istreambuf_iterator<char>()};
    if (bytes.empty() || bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return std::nullopt;
    }
    int width = 0;
    int height = 0;
    int channels_in_file = 0;
    stbi_uc* pixels = stbi_load_from_memory(bytes.data(),
                                            static_cast<int>(bytes.size()),
                                            &width,
                                            &height,
                                            &channels_in_file,
                                            kChannels);
    if (pixels == nullptr) {
        return std::nullopt;
    }
    Image image;
    image.width = static_cast<std::uint32_t>(width);
    image.height = static_cast<std::uint32_t>(height);
    const std::span<const stbi_uc> data(pixels, image.pixelCount() * kChannels);
    image.rgba.assign(data.begin(), data.end());
    stbi_image_free(pixels);
    return image;
}

bool savePng(const std::filesystem::path& path, const Image& image)
{
    if (image.width == 0 || image.height == 0
        || image.rgba.size() != image.pixelCount() * kChannels) {
        return false;
    }
    std::vector<std::uint8_t> bytes;
    const int stride = static_cast<int>(image.width) * kChannels;
    if (stbi_write_png_to_func(&appendBytes,
                               &bytes,
                               static_cast<int>(image.width),
                               static_cast<int>(image.height),
                               kChannels,
                               image.rgba.data(),
                               stride)
        == 0) {
        return false;
    }
    std::error_code error;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), error);
        if (error) {
            return false;
        }
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    // ofstream はバイト列を char で受け取る
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const auto* chars = reinterpret_cast<const char*>(bytes.data());
    file.write(chars, static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(file);
}

std::string ImageComparison::summary() const
{
    if (!sizeMatches) {
        return "image sizes differ";
    }
    const double percent = totalPixels == 0 ? 0.0
                                            : 100.0 * static_cast<double>(mismatchedPixels)
                                                  / static_cast<double>(totalPixels);
    return std::format("{} of {} pixels differ ({:.3f}%), max channel difference {}",
                       mismatchedPixels,
                       totalPixels,
                       percent,
                       maxChannelDiff);
}

ImageComparison compareImages(const Image& expected,
                              const Image& actual,
                              const ImageTolerance& tolerance)
{
    ImageComparison result;
    result.sizeMatches = expected.width == actual.width && expected.height == actual.height
                         && expected.rgba.size() == expected.pixelCount() * kChannels
                         && actual.rgba.size() == actual.pixelCount() * kChannels;
    if (!result.sizeMatches) {
        return result;
    }
    result.totalPixels = expected.pixelCount();
    result.diff.width = expected.width;
    result.diff.height = expected.height;
    result.diff.rgba.resize(expected.rgba.size());

    const std::span<const std::uint8_t> expected_bytes(expected.rgba);
    const std::span<const std::uint8_t> actual_bytes(actual.rgba);
    const std::span<std::uint8_t> diff_bytes(result.diff.rgba);
    for (std::size_t i = 0; i < result.totalPixels; ++i) {
        const std::size_t offset = i * kChannels;
        const auto want = expected_bytes.subspan(offset, kChannels);
        const auto got = actual_bytes.subspan(offset, kChannels);
        int pixel_diff = 0;
        for (std::size_t channel = 0; channel < kChannels; ++channel) {
            pixel_diff = std::max(pixel_diff,
                                  std::abs(int{ppa3d::core::spanAt(want, channel)}
                                           - int{ppa3d::core::spanAt(got, channel)}));
        }
        result.maxChannelDiff = std::max(result.maxChannelDiff, pixel_diff);

        const auto out = diff_bytes.subspan(offset, kChannels);
        if (pixel_diff > tolerance.channel) {
            ++result.mismatchedPixels;
            ppa3d::core::spanAt(out, 0) = std::numeric_limits<std::uint8_t>::max();
            ppa3d::core::spanAt(out, 1) = 0;
            ppa3d::core::spanAt(out, 2) = 0;
        } else {
            const std::uint8_t gray = dimmedGray(want);
            ppa3d::core::spanAt(out, 0) = gray;
            ppa3d::core::spanAt(out, 1) = gray;
            ppa3d::core::spanAt(out, 2) = gray;
        }
        ppa3d::core::spanAt(out, 3) = std::numeric_limits<std::uint8_t>::max();
    }
    const double allowed = tolerance.mismatchRatio * static_cast<double>(result.totalPixels);
    result.matches = static_cast<double>(result.mismatchedPixels) <= allowed;
    return result;
}

} // namespace ppa3d::test
