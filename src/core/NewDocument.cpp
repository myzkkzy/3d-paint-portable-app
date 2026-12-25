#include "core/NewDocument.h"

#include "core/Channel.h"
#include "core/Mesh.h"
#include "core/UvCheck.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ppa3d::core {

namespace {

/// 文字列の前後の空白を除く
std::string_view trim(std::string_view text) noexcept
{
    const auto is_space = [](char letter) {
        return std::isspace(static_cast<unsigned char>(letter)) != 0;
    };
    while (!text.empty() && is_space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && is_space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

/// 大文字・小文字を区別せずに比べる（ASCII だけ）
bool equalsIgnoreCase(std::string_view left, std::string_view right) noexcept
{
    return std::ranges::equal(left, right, [](char left_letter, char right_letter) {
        return std::tolower(static_cast<unsigned char>(left_letter))
               == std::tolower(static_cast<unsigned char>(right_letter));
    });
}

} // namespace

std::uint32_t textureSize(TextureResolution resolution) noexcept
{
    constexpr std::uint32_t kSmallest = 256; // Size256 の 1 辺。1 つ上がるごとに 2 倍
    return kSmallest << static_cast<std::uint32_t>(resolution);
}

std::string_view toString(TextureResolution resolution) noexcept
{
    switch (resolution) {
    case TextureResolution::Size256:
        return "256";
    case TextureResolution::Size512:
        return "512";
    case TextureResolution::Size1K:
        return "1K";
    case TextureResolution::Size2K:
        return "2K";
    case TextureResolution::Size4K:
        return "4K";
    case TextureResolution::Size8K:
        return "8K";
    }
    return "?";
}

std::optional<TextureResolution> parseTextureResolution(std::string_view text)
{
    text = trim(text);
    for (const TextureResolution resolution : kTextureResolutions) {
        if (equalsIgnoreCase(text, toString(resolution))) {
            return resolution;
        }
    }
    // 1 辺の画素数（"2048" など）。候補の画素数と、文字列としてそのまま同じときだけ受け付ける
    for (const TextureResolution resolution : kTextureResolutions) {
        if (text == std::to_string(textureSize(resolution))) {
            return resolution;
        }
    }
    return std::nullopt;
}

TextureResolution fitTextureResolution(TextureResolution requested, std::uint32_t max_size) noexcept
{
    TextureResolution fitted = kTextureResolutions.front();
    for (const TextureResolution resolution : kTextureResolutions) {
        if (resolution <= requested && textureSize(resolution) <= max_size) {
            fitted = resolution;
        }
    }
    return fitted;
}

std::uint64_t textureBytes(TextureResolution resolution,
                           std::uint32_t bytes_per_texel,
                           bool mipmaps) noexcept
{
    std::uint64_t size = textureSize(resolution);
    std::uint64_t bytes = 0;
    while (true) {
        bytes += size * size * bytes_per_texel;
        if (!mipmaps || size == 1) {
            return bytes;
        }
        size /= 2;
    }
}

std::optional<NewDocumentPlan> planNewDocument(const Model& model,
                                               const UvReport& uv_report,
                                               TextureResolution resolution)
{
    if (!uv_report.isPaintable() || model.materials.empty()) {
        return std::nullopt;
    }

    // 三角形を持つマテリアルの印を付ける（同じマテリアルの区分が離れていても 1 つにする。ADR-036）
    std::vector<bool> used(model.materials.size(), false);
    if (model.mesh.submeshes.empty()) {
        used.front() = model.mesh.triangleCount() > 0;
    }
    for (const Submesh& submesh : model.mesh.submeshes) {
        if (submesh.indexCount > 0 && submesh.materialIndex < used.size()) {
            used.at(submesh.materialIndex) = true;
        }
    }

    NewDocumentPlan plan{.resolution = resolution, .textureSets = {}, .importedLayerName = {}};
    for (std::size_t index = 0; index < used.size(); ++index) {
        if (!used.at(index)) {
            continue;
        }
        const Material& material = model.materials.at(index);
        TextureSetPlan set{.materialIndex = static_cast<std::uint32_t>(index),
                           .name = material.name,
                           .initialBaseColor = material.baseColor,
                           .initialRoughness = material.roughness,
                           .initialMetallic = material.metallic,
                           .importedChannels = {}};
        for (const Channel channel : kChannels) {
            if (material.textures.at(channelIndex(channel))) {
                set.importedChannels.push_back(channel);
            }
        }
        plan.textureSets.push_back(std::move(set));
    }
    if (plan.textureSets.empty()) {
        return std::nullopt;
    }
    return plan;
}

} // namespace ppa3d::core
