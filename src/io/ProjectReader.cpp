#include "io/ProjectReader.h"

#include "core/Channel.h"
#include "core/Document.h"
#include "core/Image.h"
#include "core/NewDocument.h"
#include "io/ProjectJson.h"

#include <stb_image.h>
#include <zip/zip.h>

#include <algorithm>
#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ppa3d::io {

namespace {

/// project.json の大きさの上限（普通は数 KB。壊れたファイルで大きなメモリを確保しない）
constexpr std::uint64_t kMaxJsonBytes = std::uint64_t{64} * 1024 * 1024;
/// 画像の大きさの上限に足す余り（PNG の見出しなど）
constexpr std::uint64_t kImageMarginBytes = std::uint64_t{1024} * 1024;
/// PNG の先頭から IHDR の幅・高さ・ビット深度・色の種類までのバイト数
constexpr std::size_t kPngHeaderBytes = 26;
constexpr std::array<std::uint8_t, 8> kPngSignature{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
/// PNG の中の位置（ADR-058）
constexpr std::size_t kIhdrTypeOffset = 12;
constexpr std::size_t kWidthOffset = 16;
constexpr std::size_t kHeightOffset = 20;
/// RGBA の値の数
constexpr int kRgbaComponents = 4;

/// path を読み込み用に開く。Windows では日本語を含むパスも開けるように、ワイド文字で開く（ADR-057）
std::FILE* openForReading(const std::filesystem::path& path) noexcept
{
#ifdef _WIN32
    std::FILE* file = nullptr;
    return _wfopen_s(&file, path.c_str(), L"rb") == 0 ? file : nullptr;
#else
    return std::fopen(path.c_str(), "rb");
#endif
}

ProjectReadError failure(ProjectReadErrorCode code, std::string detail)
{
    return {.code = code, .detail = std::move(detail)};
}

/// offset から 4 バイトの、ビッグエンディアンの整数（PNG の数の並び）
std::uint32_t bigEndian32(std::span<const std::uint8_t> bytes, std::size_t offset)
{
    constexpr unsigned kBitsPerByte = 8;
    std::uint32_t value = 0;
    for (const std::uint8_t byte : bytes.subspan(offset, sizeof(std::uint32_t))) {
        value = (value << kBitsPerByte) | byte;
    }
    return value;
}

/// 画素の値の数（RGBA なら 4、グレーとアルファなら 2）
int componentsOf(core::ChannelFormat format) noexcept
{
    switch (format) {
    case core::ChannelFormat::Rgba8Srgb:
    case core::ChannelFormat::Rgba8Unorm:
        return kRgbaComponents;
    case core::ChannelFormat::Rg8Unorm:
    case core::ChannelFormat::Rg16Unorm:
        return 2; // 値と不透明度（グレーとアルファ。ADR-069）
    }
    return kRgbaComponents;
}

/// png を format の画素に戻す。大きさが side × side でなければ InvalidImage
ProjectReadError decodePng(std::span<const std::uint8_t> png,
                           core::ChannelFormat format,
                           std::uint32_t side,
                           core::TextureImage& image)
{
    if (png.size() > static_cast<std::size_t>(INT_MAX)) {
        return failure(ProjectReadErrorCode::InvalidImage, "the image is too large");
    }
    const int length = static_cast<int>(png.size());
    int width = 0;
    int height = 0;
    int components = 0;
    if (stbi_info_from_memory(png.data(), length, &width, &height, &components) == 0) {
        return failure(ProjectReadErrorCode::InvalidImage,
                       std::string("not a PNG: ") + stbi_failure_reason());
    }
    if (std::cmp_not_equal(side, width) || std::cmp_not_equal(side, height)) {
        return failure(ProjectReadErrorCode::InvalidImage,
                       std::format("the image is {} x {}, not {} x {}", width, height, side, side));
    }
    // 値の数が違う PNG（RGB など）は、テクスチャの形式に直して読む
    const int wanted = componentsOf(format);
    const std::size_t values = std::size_t{side} * side * static_cast<std::size_t>(wanted);
    image.format = format;
    image.width = side;
    image.height = side;
    if (format == core::ChannelFormat::Rg16Unorm) {
        stbi_us* pixels
            = stbi_load_16_from_memory(png.data(), length, &width, &height, &components, wanted);
        if (pixels == nullptr) {
            return failure(ProjectReadErrorCode::InvalidImage,
                           std::string("cannot decode the PNG: ") + stbi_failure_reason());
        }
        // テクスチャと同じリトルエンディアンの 16bit にする（Windows の x64・ARM64）
        image.pixels.resize(values * sizeof(stbi_us));
        std::memcpy(image.pixels.data(), pixels, image.pixels.size());
        stbi_image_free(pixels);
        return {};
    }
    stbi_uc* pixels = stbi_load_from_memory(png.data(), length, &width, &height, &components, wanted);
    if (pixels == nullptr) {
        return failure(ProjectReadErrorCode::InvalidImage,
                       std::string("cannot decode the PNG: ") + stbi_failure_reason());
    }
    const std::span<const stbi_uc> decoded(pixels, values);
    image.pixels.assign(decoded.begin(), decoded.end());
    stbi_image_free(pixels);
    return {};
}

} // namespace

/// 開いている zip と、その下のファイル
struct ProjectReader::Archive
{
    std::FILE* file = nullptr;
    zip_t* zip = nullptr;

    Archive() = default;
    ~Archive()
    {
        if (zip != nullptr) {
            zip_cstream_close(zip); // ファイルは閉じない
        }
        if (file != nullptr) {
            static_cast<void>(std::fclose(file));
        }
    }
    Archive(const Archive&) = delete;
    Archive& operator=(const Archive&) = delete;
    Archive(Archive&&) = delete;
    Archive& operator=(Archive&&) = delete;

    /// name のエントリーを読む。無ければ nullopt。max_bytes より大きければ空の vector
    [[nodiscard]] std::optional<std::vector<std::uint8_t>> read(const std::string& name,
                                                                std::uint64_t max_bytes) const
    {
        if (zip_entry_open(zip, name.c_str()) < 0) {
            return std::nullopt;
        }
        const std::uint64_t bytes = zip_entry_size(zip);
        std::vector<std::uint8_t> data;
        if (bytes <= max_bytes) {
            data.resize(static_cast<std::size_t>(bytes));
            const auto read_bytes = zip_entry_noallocread(zip, data.data(), data.size());
            if (read_bytes < 0 || std::cmp_not_equal(read_bytes, data.size())) {
                data.clear();
            }
        }
        zip_entry_close(zip);
        return data;
    }

    /// document の確保済みのチャンネルの画像がすべてあり、PNG の大きさが side × side か（画素には戻さない）
    [[nodiscard]] ProjectReadError checkImages(const core::Document& document,
                                               std::uint32_t side) const
    {
        for (const core::TextureSet& set : document.textureSets()) {
            for (const core::Layer& layer : set.layers) {
                for (const core::Channel channel : core::kChannels) {
                    if (layer.isAllocated(channel)) {
                        if (ProjectReadError error = checkImage(layerImageEntry(layer.id(), channel),
                                                                side);
                            !error.ok()) {
                            return error;
                        }
                    }
                }
            }
        }
        return {};
    }

    /// name の PNG の見出しを読み、大きさが side × side か
    [[nodiscard]] ProjectReadError checkImage(const std::string& name, std::uint32_t side) const
    {
        const auto header = head(name);
        if (!header) {
            return failure(ProjectReadErrorCode::MissingImage, name + " is missing");
        }
        if (!std::equal(kPngSignature.begin(), kPngSignature.end(), header->begin())
            || std::memcmp(&header->at(kIhdrTypeOffset), "IHDR", 4) != 0) {
            return failure(ProjectReadErrorCode::InvalidImage, name + " is not a PNG");
        }
        const std::uint32_t width = bigEndian32(*header, kWidthOffset);
        const std::uint32_t height = bigEndian32(*header, kHeightOffset);
        if (width != side || height != side) {
            return failure(ProjectReadErrorCode::InvalidImage,
                           std::format("{} is {} x {}, not {} x {}", name, width, height, side, side));
        }
        return {};
    }

    /// name のエントリーの先頭 bytes バイト。無い・短ければ nullopt
    [[nodiscard]] std::optional<std::array<std::uint8_t, kPngHeaderBytes>> head(
        const std::string& name) const
    {
        if (zip_entry_open(zip, name.c_str()) < 0) {
            return std::nullopt;
        }
        std::array<std::uint8_t, kPngHeaderBytes> data{};
        const auto read_bytes = zip_entry_noallocreadwithoffset(zip, 0, data.size(), data.data());
        zip_entry_close(zip);
        if (std::cmp_not_equal(read_bytes, data.size())) {
            return std::nullopt;
        }
        return data;
    }
};

ProjectReader::ProjectReader() = default;

ProjectReader::~ProjectReader()
{
    close();
}

ProjectReadError ProjectReader::open(const std::filesystem::path& path) noexcept
{
    try {
        close();
        auto archive = std::make_unique<Archive>();
        archive->file = openForReading(path);
        if (archive->file == nullptr) {
            return failure(ProjectReadErrorCode::OpenFailed, "cannot open the file");
        }
        int error = 0;
        archive->zip = zip_cstream_openwitherror(archive->file, 0, 'r', &error);
        if (archive->zip == nullptr) {
            return failure(ProjectReadErrorCode::NotAProject, "not a zip file");
        }
        const std::optional<std::vector<std::uint8_t>> json = archive->read(std::string(
                                                                                kProjectJsonEntry),
                                                                            kMaxJsonBytes);
        if (!json) {
            return failure(ProjectReadErrorCode::NotAProject, "project.json is missing");
        }
        if (json->empty()) {
            return failure(ProjectReadErrorCode::BrokenJson, "cannot read project.json");
        }
        ProjectParseResult parsed = parseProjectJson(
            std::string_view(reinterpret_cast<const char*>(json->data()), // NOLINT
                             json->size()));
        if (!parsed.error.ok() || !parsed.contents) {
            return parsed.error;
        }
        // 確保済みのチャンネルの画像がすべてあり、大きさが合うかを、画素に戻す前に確かめる
        const std::uint32_t size = core::textureSize(parsed.contents->document.resolution());
        if (ProjectReadError checked = archive->checkImages(parsed.contents->document, size);
            !checked.ok()) {
            return checked;
        }
        m_archive = std::move(archive);
        m_contents = std::move(parsed.contents);
        m_size = size;
        return {};
    } catch (...) {
        return failure(ProjectReadErrorCode::OpenFailed, {});
    }
}

std::optional<ProjectContents> ProjectReader::takeContents() noexcept
{
    return std::exchange(m_contents, std::nullopt);
}

ProjectReadError ProjectReader::readImage(core::LayerId layer_id,
                                          core::Channel channel,
                                          core::TextureImage& image) noexcept
{
    try {
        if (!m_archive) {
            return failure(ProjectReadErrorCode::OpenFailed, "the project file is not open");
        }
        const core::ChannelFormat format = core::channelFormat(channel);
        // PNG は圧縮しても、画素の大きさ（と少しの余り）を大きく超えない。壊れたファイルで大きなメモリを確保しない
        const std::uint64_t max_bytes = (std::uint64_t{m_size} * m_size
                                         * core::bytesPerTexel(format) * 2)
                                        + kImageMarginBytes;
        const std::string name = layerImageEntry(layer_id, channel);
        const std::optional<std::vector<std::uint8_t>> png = m_archive->read(name, max_bytes);
        if (!png) {
            return failure(ProjectReadErrorCode::MissingImage, name + " is missing");
        }
        if (png->empty()) {
            return failure(ProjectReadErrorCode::InvalidImage, "cannot read " + name);
        }
        ProjectReadError decoded = decodePng(*png, format, m_size, image);
        if (!decoded.ok()) {
            decoded.detail = name + ": " + decoded.detail;
        }
        return decoded;
    } catch (...) {
        // メモリ不足など
        return failure(ProjectReadErrorCode::InvalidImage, {});
    }
}

void ProjectReader::close() noexcept
{
    m_archive.reset();
    m_contents.reset();
    m_size = 0;
}

} // namespace ppa3d::io
