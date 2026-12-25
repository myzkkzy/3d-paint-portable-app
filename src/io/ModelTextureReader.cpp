#include "io/ModelTextureReader.h"

#include "core/Channel.h"
#include "core/ColorSpace.h"
#include "core/Image.h"
#include "core/ImageResample.h"
#include "core/Mesh.h"
#include "core/SpanAt.h"
#include "io/StbImageModel.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <span>
#include <string>
#include <utility>

namespace ppa3d::io {

namespace {

constexpr std::size_t kRgbaComponents = 4;
constexpr float kMaxByte = 255.0F;
constexpr std::size_t kByteLevels = 256;
/// 8bit の法線で 0 を表す値（core::packNormal と同じ。ADR-075）
constexpr float kZeroNormalByte = 128.0F;

/// 読んだ画像。壊すときに画素を解放する
class DecodedImage
{
public:
    explicit DecodedImage(std::span<const std::uint8_t> bytes) noexcept
        : m_loaded(bytes.size() <= INT_MAX
                   && ppa3dLoadModelImage(bytes.data(), static_cast<int>(bytes.size()), &m_image)
                          != 0)
    {}
    ~DecodedImage() { ppa3dFreeModelImage(&m_image); }

    DecodedImage(const DecodedImage&) = delete;
    DecodedImage& operator=(const DecodedImage&) = delete;
    DecodedImage(DecodedImage&&) = delete;
    DecodedImage& operator=(DecodedImage&&) = delete;

    [[nodiscard]] bool loaded() const noexcept { return m_loaded; }
    [[nodiscard]] core::ImageSize size() const noexcept
    {
        return {.width = static_cast<std::uint32_t>(m_image.width),
                .height = static_cast<std::uint32_t>(m_image.height)};
    }
    /// y 行目の RGBA の並び
    [[nodiscard]] std::span<const std::uint8_t> row(std::uint32_t row_index) const
    {
        const std::size_t row_bytes = std::size_t{size().width} * kRgbaComponents;
        return std::span<const std::uint8_t>(m_image.pixels, row_bytes * size().height)
            .subspan(row_bytes * row_index, row_bytes);
    }

private:
    Ppa3dModelImage m_image{};
    bool m_loaded = false;
};

/// 8bit の sRGB の値をリニアにする表（画素ごとに累乗を計算しない）
const std::array<float, kByteLevels>& srgbTable()
{
    static const std::array<float, kByteLevels> table = [] {
        std::array<float, kByteLevels> values{};
        float byte = 0.0F;
        for (float& value : values) {
            value = core::srgbToLinear(byte / kMaxByte);
            byte += 1.0F;
        }
        return values;
    }();
    return table;
}

/// 画像の 1 画素（RGBA）を、リサンプルする値（リニアの色・値・法線の向き）にする
glm::vec4 decodeTexel(std::span<const std::uint8_t> texel,
                      core::Channel channel,
                      const glm::vec4& factor)
{
    const std::uint8_t red = core::spanAt(texel, 0);
    const std::uint8_t green = core::spanAt(texel, 1);
    const std::uint8_t blue = core::spanAt(texel, 2);
    switch (channel) {
    case core::Channel::BaseColor:
        return {glm::vec3(srgbTable().at(red), srgbTable().at(green), srgbTable().at(blue))
                    * glm::vec3(factor),
                1.0F};
    case core::Channel::Normal: {
        // 8bit の 128 をちょうど 0 とみなす（平らな所を (128, 128, 255) のまま保つ。ADR-075）
        const glm::vec3 bytes(red, green, blue);
        const glm::vec3 normal = (bytes - kZeroNormalByte) / (kMaxByte - kZeroNormalByte);
        return {normal.x * factor.x, normal.y * factor.x, normal.z, 0.0F};
    }
    case core::Channel::Metallic:
        return {static_cast<float>(blue) / kMaxByte * factor.x, 0.0F, 0.0F, 0.0F};
    case core::Channel::Roughness:
    case core::Channel::Height: // 高さのテクスチャは読まない（glTF に無い）
        break;
    }
    return {static_cast<float>(green) / kMaxByte * factor.x, 0.0F, 0.0F, 0.0F};
}

std::uint8_t toByte(float value)
{
    return static_cast<std::uint8_t>(std::lround(glm::clamp(value, 0.0F, 1.0F) * kMaxByte));
}

glm::vec3 unitOrFlat(const glm::vec3& normal)
{
    const float length = glm::length(normal);
    return length > 0.0F ? normal / length : glm::vec3(0.0F, 0.0F, 1.0F);
}

/// リサンプルした値を、レイヤーのテクスチャの 1 テクセルにする（不透明度は 1）
void encodeTexel(const glm::vec4& value, core::Channel channel, std::span<std::uint8_t> texel)
{
    if (texel.size() == 2) {
        core::spanAt(texel, 0) = toByte(value.x);
        core::spanAt(texel, 1) = UINT8_MAX;
        return;
    }
    const glm::vec3 color = channel == core::Channel::Normal
                                ? core::packNormal(unitOrFlat(glm::vec3(value)))
                                : core::linearToSrgb(glm::clamp(glm::vec3(value),
                                                                glm::vec3(0.0F),
                                                                glm::vec3(1.0F)));
    core::spanAt(texel, 0) = toByte(color.x);
    core::spanAt(texel, 1) = toByte(color.y);
    core::spanAt(texel, 2) = toByte(color.z);
    core::spanAt(texel, 3) = UINT8_MAX;
}

} // namespace

bool canReadModelImage(std::span<const std::uint8_t> bytes) noexcept
{
    return !bytes.empty() && bytes.size() <= INT_MAX
           && ppa3dCanLoadModelImage(bytes.data(), static_cast<int>(bytes.size())) != 0;
}

bool readModelTexture(const core::ModelImage& source,
                      core::Channel channel,
                      const glm::vec4& factor,
                      std::uint32_t size,
                      core::TextureImage& image,
                      std::string& detail) noexcept
{
    try {
        if (channel == core::Channel::Height) {
            detail = "height textures are not supported";
            return false;
        }
        const DecodedImage decoded(source.bytes);
        if (!decoded.loaded()) {
            const char* reason = ppa3dModelImageFailureReason();
            detail = source.name + ": " + (reason != nullptr ? reason : "cannot decode the image");
            return false;
        }
        core::TextureImage result{.format = core::channelFormat(channel),
                                  .width = size,
                                  .height = size,
                                  .pixels = {}};
        const std::size_t texel_bytes = core::bytesPerTexel(result.format);
        const std::size_t row_bytes = std::size_t{size} * texel_bytes;
        result.pixels.resize(row_bytes * size);
        const std::span<std::uint8_t> pixels(result.pixels);
        core::resampleImage(
            decoded.size(),
            {.width = size, .height = size},
            [&](std::uint32_t row_index, std::span<glm::vec4> row) {
                const std::span<const std::uint8_t> bytes = decoded.row(row_index);
                std::size_t offset = 0;
                for (glm::vec4& value : row) {
                    value = decodeTexel(bytes.subspan(offset, kRgbaComponents), channel, factor);
                    offset += kRgbaComponents;
                }
            },
            [&](std::uint32_t row_index, std::span<const glm::vec4> row) {
                std::size_t offset = row_bytes * row_index;
                for (const glm::vec4& value : row) {
                    encodeTexel(value, channel, pixels.subspan(offset, texel_bytes));
                    offset += texel_bytes;
                }
            });
        image = std::move(result);
        return true;
    } catch (const std::exception&) {
        // メモリ不足など（detail に文字列を作ると、また失敗するかもしれない）
        return false;
    }
}

} // namespace ppa3d::io
