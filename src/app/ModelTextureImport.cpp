#include "app/ModelTextureImport.h"

#include "core/NewDocument.h"
#include "io/ModelTextureReader.h"
#include "io/ProjectReader.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace ppa3d::app {

ModelTextureImport::ModelTextureImport(const core::Document& document, core::Model model)
    : m_images(std::move(model.images))
    , m_skipped(std::move(model.skippedTextures))
    , m_size(core::textureSize(document.resolution()))
{
    for (const core::TextureSet& set : document.textureSets()) {
        const core::Material& material = model.materials.at(set.materialIndex);
        for (const core::Layer& layer : set.layers) {
            for (const core::Channel channel : core::kChannels) {
                const std::optional<core::MaterialTexture>& texture = material.textures.at(
                    core::channelIndex(channel));
                if (texture && layer.isAllocated(channel)) {
                    m_sources.push_back(
                        {.target = {.layer = layer.id(), .channel = channel}, .texture = *texture});
                }
            }
        }
    }
}

std::vector<LayerImageRef> ModelTextureImport::targets() const
{
    std::vector<LayerImageRef> result;
    result.reserve(m_sources.size());
    for (const Source& source : m_sources) {
        result.push_back(source.target);
    }
    return result;
}

const ModelTextureImport::Source* ModelTextureImport::find(core::LayerId layer,
                                                           core::Channel channel) const
{
    const auto found = std::ranges::find_if(m_sources, [&](const Source& source) {
        return source.target.layer == layer && source.target.channel == channel;
    });
    return found != m_sources.end() ? &*found : nullptr;
}

io::ProjectReadError ModelTextureImport::read(core::LayerId layer,
                                              core::Channel channel,
                                              core::TextureImage& image) const
{
    io::ProjectReadError error;
    const Source* source = find(layer, channel);
    if (source == nullptr
        || !io::readModelTexture(m_images.at(source->texture.image),
                                 channel,
                                 source->texture.factor,
                                 m_size,
                                 image,
                                 error.detail)) {
        error.code = io::ProjectReadErrorCode::InvalidImage;
    }
    return error;
}

std::vector<core::SkippedTexture> ModelTextureImport::skippedTextures(
    const std::vector<LayerImageRef>& unreadable) const
{
    std::vector<core::SkippedTexture> result = m_skipped;
    for (const LayerImageRef& target : unreadable) {
        const Source* source = find(target.layer, target.channel);
        if (source == nullptr) {
            continue;
        }
        const core::SkippedTexture skipped{.name = m_images.at(source->texture.image).name,
                                           .reason = core::SkippedTextureReason::UnsupportedFormat};
        // 同じ画像をラフネスとメタリックで使うので、1 つにまとめる
        if (std::ranges::find(result, skipped) == result.end()) {
            result.push_back(skipped);
        }
    }
    return result;
}

} // namespace ppa3d::app
