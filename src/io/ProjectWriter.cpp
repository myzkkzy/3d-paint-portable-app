#include "io/ProjectWriter.h"

#include "core/Channel.h"
#include "core/Image.h"
#include "io/PngWriter.h"

#include <zip/zip.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace ppa3d::io {

namespace {

/// 圧縮しない（PNG はもう圧縮されている。ADR-057）
constexpr int kStoreLevel = 0;
/// RGBA の値の数
constexpr std::uint32_t kRgbaComponents = 4;

/// kubazip のエラーの説明
std::string zipErrorText(int error)
{
    const char* text = zip_strerror(error);
    return text != nullptr ? std::string(text) : "error " + std::to_string(error);
}

/// path を書き込み用に開く。Windows では日本語を含むパスも開けるように、ワイド文字で開く（ADR-057）
std::FILE* openForWriting(const std::filesystem::path& path) noexcept
{
#ifdef _WIN32
    std::FILE* file = nullptr;
    return _wfopen_s(&file, path.c_str(), L"w+b") == 0 ? file : nullptr;
#else
    return std::fopen(path.c_str(), "w+b");
#endif
}

ProjectErrorCode toProjectError(ExportErrorCode code) noexcept
{
    switch (code) {
    case ExportErrorCode::None:
        return ProjectErrorCode::None;
    case ExportErrorCode::InvalidImage:
        return ProjectErrorCode::InvalidImage;
    case ExportErrorCode::EncodeFailed:
    case ExportErrorCode::CreateFailed:
    case ExportErrorCode::WriteFailed:
    case ExportErrorCode::ReplaceFailed:
        break;
    }
    return ProjectErrorCode::EncodeFailed;
}

} // namespace

/// 開いている zip と、その下のファイル
struct ProjectWriter::Archive
{
    std::FILE* file = nullptr;
    zip_t* zip = nullptr;
};

ProjectWriter::ProjectWriter(std::filesystem::path path)
    : m_path(std::move(path))
    , m_temporary(m_path)
{
    m_temporary += ".tmp";
}

ProjectWriter::~ProjectWriter()
{
    discard();
}

ProjectError ProjectWriter::open() noexcept
{
    try {
        discard();
        auto archive = std::make_unique<Archive>();
        archive->file = openForWriting(m_temporary);
        if (archive->file == nullptr) {
            return {.code = ProjectErrorCode::CreateFailed, .detail = "cannot create the file"};
        }
        int error = 0;
        archive->zip = zip_cstream_openwitherror(archive->file, kStoreLevel, 'w', &error);
        m_archive = std::move(archive);
        if (m_archive->zip == nullptr) {
            discard();
            return {.code = ProjectErrorCode::CreateFailed,
                    .detail = "cannot start the zip: " + zipErrorText(error)};
        }
        return {};
    } catch (...) {
        discard();
        return {.code = ProjectErrorCode::CreateFailed, .detail = {}};
    }
}

// 名前と中身はどちらも文字列だが、役割がはっきり違う
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
ProjectError ProjectWriter::addEntry(std::string_view name, std::string_view bytes) noexcept
{
    try {
        if (!m_archive) {
            return {.code = ProjectErrorCode::NotOpen, .detail = "the project file is not open"};
        }
        const std::string entry(name);
        int error = zip_entry_open(m_archive->zip, entry.c_str());
        if (error < 0) {
            return {.code = ProjectErrorCode::WriteFailed,
                    .detail = "cannot add " + entry + ": " + zipErrorText(error)};
        }
        error = zip_entry_write(m_archive->zip, bytes.data(), bytes.size());
        const int closed = zip_entry_close(m_archive->zip);
        if (error < 0 || closed < 0) {
            return {.code = ProjectErrorCode::WriteFailed,
                    .detail = "cannot write " + entry + ": "
                              + zipErrorText(error < 0 ? error : closed)};
        }
        return {};
    } catch (...) {
        // メモリ不足など。説明の文字列も確保しない
        return {.code = ProjectErrorCode::WriteFailed, .detail = {}};
    }
}

ProjectError ProjectWriter::addImage(std::string_view name, const core::TextureImage& image) noexcept
{
    try {
        PngSource source{.width = image.width,
                         .height = image.height,
                         .components = kRgbaComponents,
                         .pixels = image.pixels,
                         .srgb = false};
        switch (image.format) {
        case core::ChannelFormat::Rgba8Srgb:
            source.srgb = true; // ベースカラーの値は sRGB のまま入れる（ADR-012）
            break;
        case core::ChannelFormat::Rgba8Unorm:
            break;
        case core::ChannelFormat::Rg8Unorm:
            source.components = 2; // 値と不透明度を、グレーとアルファで入れる（ADR-069）
            break;
        case core::ChannelFormat::Rg16Unorm:
            return addImage16(name, image);
        }
        std::vector<std::uint8_t> png;
        if (const ExportError encoded = encodePng(source, png); !encoded.ok()) {
            return {.code = toProjectError(encoded.code), .detail = encoded.detail};
        }
        // zip にはバイト列をそのまま渡す
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        const std::string_view bytes(reinterpret_cast<const char*>(png.data()), png.size());
        return addEntry(name, bytes);
    } catch (...) {
        return {.code = ProjectErrorCode::EncodeFailed, .detail = {}};
    }
}

ProjectError ProjectWriter::addImage16(std::string_view name, const core::TextureImage& image)
{
    // テクスチャの画素は、リトルエンディアンの 16bit の値が R・G の順に並ぶ（値と不透明度。ADR-069）
    std::vector<std::uint16_t> values(image.pixels.size() / sizeof(std::uint16_t));
    std::memcpy(values.data(), image.pixels.data(), values.size() * sizeof(std::uint16_t));
    std::vector<std::uint8_t> png;
    if (const ExportError encoded = encodePng16(PngSource16{.width = image.width,
                                                            .height = image.height,
                                                            .components = 2,
                                                            .pixels = values,
                                                            .srgb = false},
                                                png);
        !encoded.ok()) {
        return {.code = toProjectError(encoded.code), .detail = encoded.detail};
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): zip にはバイト列をそのまま渡す
    const std::string_view bytes(reinterpret_cast<const char*>(png.data()), png.size());
    return addEntry(name, bytes);
}

ProjectError ProjectWriter::commit() noexcept
{
    try {
        if (!m_archive) {
            return {.code = ProjectErrorCode::NotOpen, .detail = "the project file is not open"};
        }
        std::error_code ignored;
        if (!closeArchive()) {
            std::filesystem::remove(m_temporary, ignored);
            return {.code = ProjectErrorCode::WriteFailed, .detail = "cannot finish the zip"};
        }
        std::error_code error;
        std::filesystem::rename(m_temporary, m_path, error); // 今あるファイルは置き換える
        if (error) {
            std::filesystem::remove(m_temporary, ignored);
            return {.code = ProjectErrorCode::ReplaceFailed,
                    .detail = "cannot replace the file (error " + std::to_string(error.value())
                              + ")"};
        }
        return {};
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(m_temporary, ignored);
        return {.code = ProjectErrorCode::WriteFailed, .detail = {}};
    }
}

bool ProjectWriter::closeArchive() noexcept
{
    if (!m_archive) {
        return true;
    }
    const std::unique_ptr<Archive> archive = std::move(m_archive);
    if (archive->zip != nullptr) {
        zip_cstream_close(archive->zip); // 最後に目次を書く。ファイルは閉じない
    }
    // kubazip は閉じるときの失敗を返さないので、ファイルの状態で確かめる
    const bool flushed = std::fflush(archive->file) == 0 && std::ferror(archive->file) == 0;
    const bool closed = std::fclose(archive->file) == 0;
    return flushed && closed;
}

void ProjectWriter::discard() noexcept
{
    if (!m_archive) {
        return;
    }
    static_cast<void>(closeArchive());
    std::error_code ignored;
    std::filesystem::remove(m_temporary, ignored);
}

} // namespace ppa3d::io
