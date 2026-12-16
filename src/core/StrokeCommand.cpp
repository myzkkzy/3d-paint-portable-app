#include "core/StrokeCommand.h"

#include "core/Channel.h"
#include "core/Document.h"
#include "core/Log.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace ppa3d::core {

std::vector<StrokeLayer> prepareStrokeLayers(Document& document, std::span<const Channel> channels)
{
    std::vector<StrokeLayer> layers;
    const std::size_t index = document.activeTextureSet();
    if (channels.empty() || index >= document.textureSets().size()) {
        return layers;
    }
    Layer* layer = document.findLayer(document.textureSets().at(index).activeLayer);
    if (layer == nullptr || layer->isLocked()) {
        return layers;
    }
    StrokeLayer stroke_layer{.layer = layer->id(), .allocatedChannels = {}};
    // 初めて確保したチャンネルは、取り消したら手放す（ADR-040）
    for (const Channel channel : channels) {
        if (layer->allocate(channel)) {
            stroke_layer.allocatedChannels.push_back(channel);
        }
    }
    layers.push_back(std::move(stroke_layer));
    return layers;
}

StrokeCommand::StrokeCommand(std::vector<StrokeLayer> layers, std::unique_ptr<PixelChange> pixels)
    : m_layers(std::move(layers))
    , m_pixels(std::move(pixels))
{}

void StrokeCommand::undo(Document& document)
{
    if (m_pixels) {
        m_pixels->undo();
    }
    for (const StrokeLayer& stroke_layer : m_layers) {
        Layer* layer = document.findLayer(stroke_layer.layer);
        if (layer == nullptr) {
            // 履歴は順に戻すので、塗ったレイヤーは必ずある。無ければ履歴の使い方の誤り
            log::error("core",
                       "Undo stroke: layer {} not found",
                       static_cast<std::uint32_t>(stroke_layer.layer));
            continue;
        }
        for (const Channel channel : stroke_layer.allocatedChannels) {
            layer->release(channel);
        }
    }
}

void StrokeCommand::redo(Document& document)
{
    for (const StrokeLayer& stroke_layer : m_layers) {
        Layer* layer = document.findLayer(stroke_layer.layer);
        if (layer == nullptr) {
            log::error("core",
                       "Redo stroke: layer {} not found",
                       static_cast<std::uint32_t>(stroke_layer.layer));
            continue;
        }
        for (const Channel channel : stroke_layer.allocatedChannels) {
            layer->allocate(channel);
        }
    }
    if (m_pixels) {
        m_pixels->redo();
    }
}

std::size_t StrokeCommand::memoryBytes() const noexcept
{
    return m_pixels ? m_pixels->memoryBytes() : 0;
}

} // namespace ppa3d::core
