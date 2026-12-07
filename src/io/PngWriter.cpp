#include "io/PngWriter.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <limits>
#include <span>
#include <string>
#include <system_error>
#include <vector>

// stb の実装は StbImageWrite.c でビルドする
#include <stb_image_write.h>

namespace ppa3d::io {

namespace {

constexpr std::size_t kChannels = 4;

/// PNG の先頭の署名（8 バイト）と IHDR チャンク（25 バイト）の長さ。sRGB チャンクはこの直後に入れる
constexpr std::size_t kHeaderSize = 33;
/// sRGB チャンク：長さ 1、種類 "sRGB"、レンダリングの意図 0（perceptual）、CRC
constexpr std::array<std::uint8_t, 13>
    kSrgbChunk{0x00, 0x00, 0x00, 0x01, 's', 'R', 'G', 'B', 0x00, 0xAE, 0xCE, 0x1C, 0xE9};

/// stbi_write_png_to_func の書き出し先
struct PngBytes
{
    std::vector<std::uint8_t> data;
    bool outOfMemory = false;
};

/// 引数は stb の決まった形。C のコードから呼ばれるので例外を出さない
void appendBytes(void* context, // NOLINT(bugprone-easily-swappable-parameters)
                 void* data,
                 int size) noexcept
{
    auto* bytes = static_cast<PngBytes*>(context);
    const std::span<const std::uint8_t> chunk(static_cast<const std::uint8_t*>(data),
                                              static_cast<std::size_t>(size));
    try {
        bytes->data.insert(bytes->data.end(), chunk.begin(), chunk.end());
    } catch (const std::exception&) {
        bytes->outOfMemory = true;
    }
}

bool isValid(const core::ImageRgba8& image) noexcept
{
    // stb は大きさを int で扱う
    constexpr std::size_t kMaxBytes = std::numeric_limits<int>::max();
    const std::uint64_t pixels = std::uint64_t{image.width} * image.height;
    return pixels > 0 && pixels <= kMaxBytes / kChannels
           && image.pixels.size() == pixels * kChannels;
}

void writeBytes(std::ofstream& file, std::span<const std::uint8_t> bytes)
{
    // ofstream はバイト列を char で受け取る
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const auto* chars = reinterpret_cast<const char*>(bytes.data());
    file.write(chars, static_cast<std::streamsize>(bytes.size()));
}

ExportError encodeAndWrite(const std::filesystem::path& path, const core::ImageRgba8& image)
{
    if (!isValid(image)) {
        return {.code = ExportErrorCode::InvalidImage,
                .detail = "the image is empty, too large or has the wrong size"};
    }
    PngBytes png;
    const int written = stbi_write_png_to_func(&appendBytes,
                                               &png,
                                               static_cast<int>(image.width),
                                               static_cast<int>(image.height),
                                               static_cast<int>(kChannels),
                                               image.pixels.data(),
                                               static_cast<int>(image.width * kChannels));
    if (written == 0 || png.outOfMemory || png.data.size() <= kHeaderSize) {
        return {.code = ExportErrorCode::EncodeFailed, .detail = "cannot encode the PNG"};
    }

    std::filesystem::path temporary = path;
    temporary += ".tmp";
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    if (!file) {
        return {.code = ExportErrorCode::CreateFailed, .detail = "cannot create the file"};
    }
    const std::span<const std::uint8_t> bytes(png.data);
    writeBytes(file, bytes.first(kHeaderSize));
    writeBytes(file, kSrgbChunk);
    writeBytes(file, bytes.subspan(kHeaderSize));
    file.close(); // 残りを書き出す。失敗は fail で分かる
    std::error_code error;
    std::error_code ignored;
    if (file.fail()) {
        std::filesystem::remove(temporary, ignored);
        return {.code = ExportErrorCode::WriteFailed, .detail = "cannot write the file"};
    }
    std::filesystem::rename(temporary, path, error); // 今あるファイルは置き換える
    if (error) {
        std::filesystem::remove(temporary, ignored);
        return {.code = ExportErrorCode::ReplaceFailed,
                .detail = "cannot replace the file (error " + std::to_string(error.value()) + ")"};
    }
    return {};
}

} // namespace

ExportError writePng(const std::filesystem::path& path, const core::ImageRgba8& image) noexcept
{
    try {
        return encodeAndWrite(path, image);
    } catch (const std::exception&) {
        // メモリ不足など。説明の文字列も確保しない
        return ExportError{.code = ExportErrorCode::EncodeFailed, .detail = {}};
    }
}

} // namespace ppa3d::io
