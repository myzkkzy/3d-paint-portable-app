#include "core/Document.h"

#include "core/Channel.h"
#include "core/NewDocument.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ppa3d::core {

Layer::Layer(LayerId layer_id, std::string name)
    : m_id(layer_id)
    , m_name(std::move(name))
{}

void Layer::setOpacity(float opacity) noexcept
{
    m_opacity = std::isnan(opacity) ? 1.0F : std::clamp(opacity, 0.0F, 1.0F);
}

bool Layer::isAllocated(Channel channel) const noexcept
{
    return m_allocated.at(channelIndex(channel));
}

bool Layer::allocate(Channel channel) noexcept
{
    const std::size_t index = channelIndex(channel);
    if (m_allocated.at(index)) {
        return false;
    }
    m_allocated.at(index) = true;
    m_enabled.at(index) = true;
    return true;
}

void Layer::release(Channel channel) noexcept
{
    m_allocated.at(channelIndex(channel)) = false;
}

bool Layer::isEnabled(Channel channel) const noexcept
{
    return m_enabled.at(channelIndex(channel));
}

void Layer::setEnabled(Channel channel, bool enabled) noexcept
{
    m_enabled.at(channelIndex(channel)) = enabled;
}

std::size_t Layer::allocatedCount() const noexcept
{
    return static_cast<std::size_t>(std::ranges::count(m_allocated, true));
}

float clampHeightStrength(float strength) noexcept
{
    return std::isnan(strength) ? kDefaultHeightStrength
                                : std::clamp(strength, 0.0F, kMaxHeightStrength);
}

std::size_t TextureSet::indexOf(LayerId layer_id) const noexcept
{
    const auto found = std::ranges::find(layers, layer_id, &Layer::id);
    return static_cast<std::size_t>(std::distance(layers.begin(), found));
}

Document::Document(TextureResolution resolution) noexcept
    : m_resolution(resolution)
{}

Document Document::create(const NewDocumentPlan& plan, std::string_view first_layer_name)
{
    Document document(plan.resolution);
    document.m_textureSets.reserve(plan.textureSets.size());
    for (const TextureSetPlan& set_plan : plan.textureSets) {
        TextureSet set{.materialIndex = set_plan.materialIndex,
                       .name = set_plan.name,
                       .baseValues = defaultChannelValues(),
                       .layers = {},
                       .activeLayer = {}};
        set.baseValues.at(channelIndex(Channel::BaseColor)) = set_plan.initialBaseColor;
        if (set_plan.initialRoughness) {
            set.baseValues.at(channelIndex(Channel::Roughness)).x = *set_plan.initialRoughness;
        }
        if (set_plan.initialMetallic) {
            set.baseValues.at(channelIndex(Channel::Metallic)).x = *set_plan.initialMetallic;
        }
        document.m_textureSets.push_back(std::move(set));
        const std::size_t set_index = document.m_textureSets.size() - 1;
        if (!set_plan.importedChannels.empty()) {
            const LayerId imported = document.addLayer(set_index, plan.importedLayerName, 0);
            for (const Channel channel : set_plan.importedChannels) {
                document.findLayer(imported)->allocate(channel);
            }
        }
        // 塗るためのレイヤーは一番上に置き、塗る対象にする（読み込んだテクスチャを塗りつぶさない）
        document.addLayer(set_index,
                          std::string(first_layer_name),
                          document.m_textureSets.at(set_index).layers.size());
    }
    return document;
}

std::optional<Document> Document::restore(TextureResolution resolution,
                                          std::vector<TextureSet> texture_sets,
                                          std::uint32_t next_layer_id)
{
    if (texture_sets.empty()) {
        return std::nullopt;
    }
    std::set<std::uint32_t> materials;
    std::set<std::uint32_t> ids;
    for (const TextureSet& set : texture_sets) {
        if (!materials.insert(set.materialIndex).second) {
            return std::nullopt;
        }
        for (const Layer& layer : set.layers) {
            const auto id_value = static_cast<std::uint32_t>(layer.id());
            if (id_value == 0 || id_value >= next_layer_id || !ids.insert(id_value).second) {
                return std::nullopt;
            }
        }
        if (set.activeLayer != LayerId{} && set.indexOf(set.activeLayer) >= set.layers.size()) {
            return std::nullopt;
        }
    }
    Document document(resolution);
    document.m_textureSets = std::move(texture_sets);
    for (TextureSet& set : document.m_textureSets) {
        set.heightStrength = clampHeightStrength(set.heightStrength);
    }
    document.m_nextLayerId = next_layer_id;
    return document;
}

bool Document::setActiveTextureSet(std::size_t texture_set) noexcept
{
    if (texture_set >= m_textureSets.size()) {
        return false;
    }
    m_activeTextureSet = texture_set;
    return true;
}

LayerId Document::addLayer(std::size_t texture_set, std::string name, std::size_t position)
{
    TextureSet& set = m_textureSets.at(texture_set);
    const LayerId layer_id = issueLayerId();
    const std::size_t clamped = std::min(position, set.layers.size());
    set.layers.emplace(std::next(set.layers.begin(), static_cast<std::ptrdiff_t>(clamped)),
                       layer_id,
                       std::move(name));
    set.activeLayer = layer_id;
    return layer_id;
}

std::optional<RemovedLayer> Document::removeLayer(LayerId layer_id)
{
    const std::optional<std::size_t> set_index = textureSetOf(layer_id);
    if (!set_index) {
        return std::nullopt;
    }
    TextureSet& set = m_textureSets.at(*set_index);
    const std::size_t position = set.indexOf(layer_id);
    const auto found = std::next(set.layers.begin(), static_cast<std::ptrdiff_t>(position));
    RemovedLayer removed{.textureSet = *set_index, .position = position, .layer = std::move(*found)};
    set.layers.erase(found);
    if (set.activeLayer == layer_id) {
        if (set.layers.empty()) {
            set.activeLayer = LayerId{};
        } else {
            // すぐ下（一番下を外したなら、新しく一番下になったすぐ上）
            set.activeLayer = set.layers.at(position > 0 ? position - 1 : 0).id();
        }
    }
    return removed;
}

bool Document::insertLayer(std::size_t texture_set, Layer layer, std::size_t position)
{
    const auto id_value = static_cast<std::uint32_t>(layer.id());
    if (texture_set >= m_textureSets.size() || id_value == 0 || id_value >= m_nextLayerId
        || findLayer(layer.id()) != nullptr) {
        return false;
    }
    TextureSet& set = m_textureSets.at(texture_set);
    const std::size_t clamped = std::min(position, set.layers.size());
    set.layers.insert(std::next(set.layers.begin(), static_cast<std::ptrdiff_t>(clamped)),
                      std::move(layer));
    return true;
}

bool Document::moveLayer(LayerId layer_id, std::size_t position)
{
    const std::optional<std::size_t> set_index = textureSetOf(layer_id);
    if (!set_index) {
        return false;
    }
    std::vector<Layer>& layers = m_textureSets.at(*set_index).layers;
    const std::size_t from = m_textureSets.at(*set_index).indexOf(layer_id);
    const std::size_t target = std::min(position, layers.size() - 1);
    if (from == target) {
        return false;
    }
    // from と target の間を 1 つずつずらす（ほかのレイヤーの順は変えない）
    const auto first = layers.begin();
    if (from < target) {
        std::rotate(std::next(first, static_cast<std::ptrdiff_t>(from)),
                    std::next(first, static_cast<std::ptrdiff_t>(from + 1)),
                    std::next(first, static_cast<std::ptrdiff_t>(target + 1)));
    } else {
        std::rotate(std::next(first, static_cast<std::ptrdiff_t>(target)),
                    std::next(first, static_cast<std::ptrdiff_t>(from)),
                    std::next(first, static_cast<std::ptrdiff_t>(from + 1)));
    }
    return true;
}

std::optional<std::size_t> Document::textureSetOf(LayerId layer_id) const noexcept
{
    for (std::size_t i = 0; i < m_textureSets.size(); ++i) {
        if (m_textureSets.at(i).indexOf(layer_id) < m_textureSets.at(i).layers.size()) {
            return i;
        }
    }
    return std::nullopt;
}

Layer* Document::findLayer(LayerId layer_id) noexcept
{
    for (TextureSet& set : m_textureSets) {
        const std::size_t index = set.indexOf(layer_id);
        if (index < set.layers.size()) {
            return &set.layers.at(index);
        }
    }
    return nullptr;
}

const Layer* Document::findLayer(LayerId layer_id) const noexcept
{
    for (const TextureSet& set : m_textureSets) {
        const std::size_t index = set.indexOf(layer_id);
        if (index < set.layers.size()) {
            return &set.layers.at(index);
        }
    }
    return nullptr;
}

std::uint64_t Document::allocatedTextureBytes() const noexcept
{
    std::uint64_t bytes = 0;
    for (const TextureSet& set : m_textureSets) {
        for (const Layer& layer : set.layers) {
            for (const Channel channel : kChannels) {
                if (layer.isAllocated(channel)) {
                    bytes += textureBytes(m_resolution,
                                          bytesPerTexel(channelFormat(channel)),
                                          false);
                }
            }
        }
    }
    return bytes;
}

LayerId Document::issueLayerId() noexcept
{
    return LayerId{m_nextLayerId++};
}

} // namespace ppa3d::core
