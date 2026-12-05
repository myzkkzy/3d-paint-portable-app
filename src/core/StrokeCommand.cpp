#include "core/StrokeCommand.h"

#include "core/Channel.h"
#include "core/Document.h"
#include "core/Log.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace ppa3d::core {

StrokeCommand::StrokeCommand(LayerId layer,
                             std::vector<Channel> allocated_channels,
                             std::unique_ptr<PixelChange> pixels)
    : m_layer(layer)
    , m_allocatedChannels(std::move(allocated_channels))
    , m_pixels(std::move(pixels))
{}

void StrokeCommand::undo(Document& document)
{
    if (m_pixels) {
        m_pixels->undo();
    }
    Layer* layer = document.findLayer(m_layer);
    if (layer == nullptr) {
        // 履歴は順に戻すので、塗ったレイヤーは必ずある。無ければ履歴の使い方の誤り
        log::error("core", "Undo stroke: layer {} not found", static_cast<std::uint32_t>(m_layer));
        return;
    }
    for (const Channel channel : m_allocatedChannels) {
        layer->release(channel);
    }
}

void StrokeCommand::redo(Document& document)
{
    Layer* layer = document.findLayer(m_layer);
    if (layer == nullptr) {
        log::error("core", "Redo stroke: layer {} not found", static_cast<std::uint32_t>(m_layer));
        return;
    }
    for (const Channel channel : m_allocatedChannels) {
        layer->allocate(channel);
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
