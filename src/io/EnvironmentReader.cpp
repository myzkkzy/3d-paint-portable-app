#include "io/EnvironmentReader.h"

#include "core/Lighting.h"
#include "core/Log.h"
#include "core/PathText.h"
#include "io/StbImageHdr.h"

#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace ppa3d::io {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "io";

/// 読むファイルの大きさの上限（8K の HDR を圧縮なしで書いても収まる大きさ）
constexpr std::uintmax_t kMaxFileBytes = std::uintmax_t{256} << 20U;

/// 1 画素の成分の数（RGB）
constexpr std::size_t kComponents = 3;

/// ppa3dLoadHdr で読んだ画像。破棄するときに ppa3dFreeHdr で解放する
class HdrImage
{
public:
    HdrImage() = default;
    ~HdrImage() { ppa3dFreeHdr(&m_image); }
    HdrImage(const HdrImage&) = delete;
    HdrImage& operator=(const HdrImage&) = delete;
    HdrImage(HdrImage&&) = delete;
    HdrImage& operator=(HdrImage&&) = delete;

    /// bytes（.hdr ファイルの中身）を読む。読めなければ false
    [[nodiscard]] bool load(std::span<const char> bytes)
    {
        return ppa3dLoadHdr(bytes.data(), static_cast<int>(bytes.size()), &m_image) != 0
               && m_image.width > 0 && m_image.height > 0;
    }
    [[nodiscard]] std::uint32_t width() const { return static_cast<std::uint32_t>(m_image.width); }
    [[nodiscard]] std::uint32_t height() const
    {
        return static_cast<std::uint32_t>(m_image.height);
    }
    /// 画素の成分（RGB の順に width × height × 3 個）
    [[nodiscard]] std::span<const float> values() const
    {
        return {m_image.pixels, static_cast<std::size_t>(width()) * height() * kComponents};
    }

private:
    Ppa3dHdrImage m_image{.pixels = nullptr, .width = 0, .height = 0};
};

/// path の中身をすべて読む。読めなければ std::nullopt（理由はログに出す）
std::optional<std::vector<char>> readFile(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        log::warning(kLogCategory, "Cannot open the environment image {}", core::toUtf8(path));
        return std::nullopt;
    }
    const std::streamoff size = file.tellg();
    if (size <= 0 || std::cmp_greater(size, kMaxFileBytes)) {
        log::warning(kLogCategory,
                     "The environment image {} is empty or too large ({} bytes)",
                     core::toUtf8(path),
                     size);
        return std::nullopt;
    }
    std::vector<char> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!file || file.gcount() != size) {
        log::warning(kLogCategory, "Cannot read the environment image {}", core::toUtf8(path));
        return std::nullopt;
    }
    return bytes;
}

} // namespace

std::optional<core::EnvironmentImage> readEnvironmentImage(const std::filesystem::path& path)
{
    const std::optional<std::vector<char>> bytes = readFile(path);
    if (!bytes) {
        return std::nullopt; // 理由はログに出ている
    }
    static_assert(kMaxFileBytes <= std::numeric_limits<int>::max());
    HdrImage decoded;
    if (!decoded.load(*bytes)) {
        log::warning(kLogCategory,
                     "Cannot decode the environment image {}: {}",
                     core::toUtf8(path),
                     ppa3dHdrFailureReason());
        return std::nullopt;
    }

    core::EnvironmentImage image{.width = decoded.width(), .height = decoded.height(), .pixels = {}};
    const std::size_t count = static_cast<std::size_t>(image.width) * image.height;
    const std::span<const float> values = decoded.values();
    image.pixels.reserve(count);
    for (std::size_t first = 0; first < values.size(); first += kComponents) {
        const std::span<const float> rgb = values.subspan(first, kComponents);
        image.pixels.emplace_back(rgb.front(), *std::next(rgb.begin()), rgb.back());
    }
    log::info(kLogCategory,
              "Environment image loaded: {} ({}x{})",
              core::toUtf8(path),
              image.width,
              image.height);
    return image;
}

} // namespace ppa3d::io
