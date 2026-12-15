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
#include <utility>
#include <vector>

// libpng を呼ぶのは C のファイル（LibPngWrite.c）の中だけ。ADR-068
#include "io/LibPngWrite.h"

// stb の実装は StbImageWrite.c でビルドする
#include <stb_image_write.h>

namespace ppa3d::io {

namespace {

constexpr std::uint32_t kRgbaComponents = 4;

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

/// ppa3dWritePng16 の書き出し先。C のコードから呼ばれるので例外を出さない。書けなければ 0 を返す
int appendBytes16(void* context, const unsigned char* data, std::size_t size) noexcept
{
    auto* bytes = static_cast<PngBytes*>(context);
    const std::span<const std::uint8_t> chunk(data, size);
    try {
        bytes->data.insert(bytes->data.end(), chunk.begin(), chunk.end());
    } catch (const std::exception&) {
        bytes->outOfMemory = true;
        return 0;
    }
    return 1;
}

bool isValid(const PngSource16& source) noexcept
{
    const std::uint64_t pixels = std::uint64_t{source.width} * source.height;
    return (source.components == 1 || source.components == 2 || source.components == kRgbaComponents)
           && pixels > 0 && pixels <= std::numeric_limits<std::size_t>::max() / source.components
           && source.pixels.size() == pixels * source.components;
}

ExportError encode16(const PngSource16& source, std::vector<std::uint8_t>& out)
{
    if (!isValid(source)) {
        return {.code = ExportErrorCode::InvalidImage,
                .detail = "the image is empty, too large or has the wrong size"};
    }
    PngBytes png;
    const int written = ppa3dWritePng16(source.pixels.data(),
                                        source.width,
                                        source.height,
                                        source.components,
                                        source.srgb ? 1 : 0,
                                        &appendBytes16,
                                        &png);
    if (written == 0 || png.outOfMemory) {
        return {.code = ExportErrorCode::EncodeFailed, .detail = "cannot encode the PNG"};
    }
    out = std::move(png.data);
    return {};
}

bool isValid(const PngSource& source) noexcept
{
    // stb は大きさを int で扱う
    constexpr std::uint64_t kMaxBytes = std::numeric_limits<int>::max();
    const std::uint64_t pixels = std::uint64_t{source.width} * source.height;
    return (source.components == 1 || source.components == 2 || source.components == kRgbaComponents)
           && pixels > 0 && pixels <= kMaxBytes / source.components
           && source.pixels.size() == pixels * source.components;
}

ExportError encode(const PngSource& source, std::vector<std::uint8_t>& out)
{
    if (!isValid(source)) {
        return {.code = ExportErrorCode::InvalidImage,
                .detail = "the image is empty, too large or has the wrong size"};
    }
    PngBytes png;
    const int written = stbi_write_png_to_func(&appendBytes,
                                               &png,
                                               static_cast<int>(source.width),
                                               static_cast<int>(source.height),
                                               static_cast<int>(source.components),
                                               source.pixels.data(),
                                               static_cast<int>(source.width * source.components));
    if (written == 0 || png.outOfMemory || png.data.size() <= kHeaderSize) {
        return {.code = ExportErrorCode::EncodeFailed, .detail = "cannot encode the PNG"};
    }
    if (source.srgb) {
        const auto chunk_at = png.data.begin() + static_cast<std::ptrdiff_t>(kHeaderSize);
        png.data.insert(chunk_at, kSrgbChunk.begin(), kSrgbChunk.end());
    }
    out = std::move(png.data);
    return {};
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
    std::vector<std::uint8_t> png;
    if (ExportError error = encode(PngSource{.width = image.width,
                                             .height = image.height,
                                             .components = kRgbaComponents,
                                             .pixels = image.pixels,
                                             .srgb = true},
                                   png);
        !error.ok()) {
        return error;
    }

    std::filesystem::path temporary = path;
    temporary += ".tmp";
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    if (!file) {
        return {.code = ExportErrorCode::CreateFailed, .detail = "cannot create the file"};
    }
    writeBytes(file, png);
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

ExportError encodePng(const PngSource& source, std::vector<std::uint8_t>& out) noexcept
{
    try {
        return encode(source, out);
    } catch (const std::exception&) {
        return ExportError{.code = ExportErrorCode::EncodeFailed, .detail = {}};
    }
}

ExportError encodePng16(const PngSource16& source, std::vector<std::uint8_t>& out) noexcept
{
    try {
        return encode16(source, out);
    } catch (const std::exception&) {
        return ExportError{.code = ExportErrorCode::EncodeFailed, .detail = {}};
    }
}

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
