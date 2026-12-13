#include "core/LayerCommands.h"

#include "core/Channel.h"
#include "core/Document.h"
#include "core/Log.h"
#include "core/NewDocument.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace ppa3d::core {

namespace {

constexpr std::string_view kLogCategory = "core";

/// layer の確保済みのチャンネルのテクスチャの大きさ（バイト）
std::size_t allocatedBytes(const Layer& layer, TextureResolution resolution) noexcept
{
    std::uint64_t bytes = 0;
    for (const Channel channel : kChannels) {
        if (layer.isAllocated(channel)) {
            bytes += textureBytes(resolution, bytesPerTexel(channelFormat(channel)), false);
        }
    }
    return static_cast<std::size_t>(bytes);
}

/// removed を元の位置に戻す。戻せたら removed を空にする
void restoreLayer(Document& document, std::optional<RemovedLayer>& removed)
{
    if (!removed) {
        return;
    }
    const LayerId layer_id = removed->layer.id();
    if (!document.insertLayer(removed->textureSet, std::move(removed->layer), removed->position)) {
        // 履歴は順に戻すので、ここには来ない。来たら履歴の使い方の誤り
        log::error(kLogCategory,
                   "Cannot restore layer {} to texture set {}",
                   static_cast<std::uint32_t>(layer_id),
                   removed->textureSet);
    }
    removed.reset();
}

/// texture_set 番目のテクスチャセットの塗る対象を layer_id にする
void setActiveLayer(Document& document, std::size_t texture_set, LayerId layer_id)
{
    if (texture_set < document.textureSets().size()) {
        document.textureSets()[texture_set].activeLayer = layer_id;
    }
}

} // namespace

// AddLayerCommand

AddLayerCommand::AddLayerCommand(std::size_t texture_set, std::string name, LayerReleaser releaser)
    : m_textureSet(texture_set)
    , m_name(std::move(name))
    , m_releaser(std::move(releaser))
{}

AddLayerCommand::~AddLayerCommand()
{
    if (m_removed && m_releaser) {
        m_releaser(m_layer);
    }
}

bool AddLayerCommand::execute(Document& document)
{
    if (m_textureSet >= document.textureSets().size()) {
        return false;
    }
    const TextureSet& set = document.textureSets()[m_textureSet];
    m_previousActive = set.activeLayer;
    // 塗る対象のすぐ上。塗る対象が無ければ（indexOf が layers.size() を返す）一番上
    const std::size_t active_index = set.indexOf(set.activeLayer);
    const std::size_t position = active_index < set.layers.size() ? active_index + 1
                                                                  : set.layers.size();
    m_layer = document.addLayer(m_textureSet, m_name, position);
    return true;
}

void AddLayerCommand::undo(Document& document)
{
    m_removed = document.removeLayer(m_layer);
    if (!m_removed) {
        log::error(kLogCategory,
                   "Undo add layer: layer {} not found",
                   static_cast<std::uint32_t>(m_layer));
    }
    setActiveLayer(document, m_textureSet, m_previousActive);
}

void AddLayerCommand::redo(Document& document)
{
    restoreLayer(document, m_removed);
    setActiveLayer(document, m_textureSet, m_layer);
}

// DeleteLayerCommand

DeleteLayerCommand::DeleteLayerCommand(LayerId layer, LayerReleaser releaser)
    : m_layer(layer)
    , m_releaser(std::move(releaser))
{}

DeleteLayerCommand::~DeleteLayerCommand()
{
    if (m_removed && m_releaser) {
        m_releaser(m_layer);
    }
}

bool DeleteLayerCommand::execute(Document& document)
{
    const std::optional<std::size_t> texture_set = document.textureSetOf(m_layer);
    if (!texture_set || document.textureSets()[*texture_set].layers.size() <= 1) {
        return false;
    }
    m_previousActive = document.textureSets()[*texture_set].activeLayer;
    m_textureBytes = allocatedBytes(*document.findLayer(m_layer), document.resolution());
    m_removed = document.removeLayer(m_layer);
    return m_removed.has_value();
}

void DeleteLayerCommand::undo(Document& document)
{
    const std::size_t texture_set = m_removed ? m_removed->textureSet : 0;
    restoreLayer(document, m_removed);
    setActiveLayer(document, texture_set, m_previousActive);
}

void DeleteLayerCommand::redo(Document& document)
{
    m_removed = document.removeLayer(m_layer);
    if (!m_removed) {
        log::error(kLogCategory,
                   "Redo delete layer: layer {} not found",
                   static_cast<std::uint32_t>(m_layer));
    }
}

// SetLayerOpacityCommand

SetLayerOpacityCommand::SetLayerOpacityCommand(LayerId layer, float opacity)
    : m_layer(layer)
    , m_opacity(opacity)
{}

bool SetLayerOpacityCommand::execute(Document& document)
{
    Layer* layer = document.findLayer(m_layer);
    if (layer == nullptr) {
        return false;
    }
    m_previous = layer->opacity();
    layer->setOpacity(m_opacity);
    m_opacity = layer->opacity(); // 0〜1 に収めた値
    return m_opacity != m_previous;
}

void SetLayerOpacityCommand::undo(Document& document)
{
    if (Layer* layer = document.findLayer(m_layer)) {
        layer->setOpacity(m_previous);
    }
}

void SetLayerOpacityCommand::redo(Document& document)
{
    if (Layer* layer = document.findLayer(m_layer)) {
        layer->setOpacity(m_opacity);
    }
}

// SetLayerVisibleCommand

SetLayerVisibleCommand::SetLayerVisibleCommand(LayerId layer, bool visible)
    : m_layer(layer)
    , m_visible(visible)
{}

bool SetLayerVisibleCommand::execute(Document& document)
{
    Layer* layer = document.findLayer(m_layer);
    if (layer == nullptr || layer->isVisible() == m_visible) {
        return false;
    }
    layer->setVisible(m_visible);
    return true;
}

void SetLayerVisibleCommand::undo(Document& document)
{
    if (Layer* layer = document.findLayer(m_layer)) {
        layer->setVisible(!m_visible);
    }
}

void SetLayerVisibleCommand::redo(Document& document)
{
    if (Layer* layer = document.findLayer(m_layer)) {
        layer->setVisible(m_visible);
    }
}

SetLayerBlendModeCommand::SetLayerBlendModeCommand(LayerId layer, BlendMode mode)
    : m_layer(layer)
    , m_mode(mode)
{}

bool SetLayerBlendModeCommand::execute(Document& document)
{
    Layer* layer = document.findLayer(m_layer);
    if (layer == nullptr || layer->blendMode() == m_mode) {
        return false;
    }
    m_previous = layer->blendMode();
    layer->setBlendMode(m_mode);
    return true;
}

void SetLayerBlendModeCommand::undo(Document& document)
{
    if (Layer* layer = document.findLayer(m_layer)) {
        layer->setBlendMode(m_previous);
    }
}

void SetLayerBlendModeCommand::redo(Document& document)
{
    if (Layer* layer = document.findLayer(m_layer)) {
        layer->setBlendMode(m_mode);
    }
}

// RenameLayerCommand

RenameLayerCommand::RenameLayerCommand(LayerId layer, std::string name)
    : m_layer(layer)
    , m_name(std::move(name))
{}

bool RenameLayerCommand::execute(Document& document)
{
    Layer* layer = document.findLayer(m_layer);
    if (layer == nullptr || m_name.empty() || layer->name() == m_name) {
        return false;
    }
    m_previous = layer->name();
    layer->setName(m_name);
    return true;
}

void RenameLayerCommand::undo(Document& document)
{
    if (Layer* layer = document.findLayer(m_layer)) {
        layer->setName(m_previous);
    }
}

void RenameLayerCommand::redo(Document& document)
{
    if (Layer* layer = document.findLayer(m_layer)) {
        layer->setName(m_name);
    }
}

// SetLayerLockedCommand

SetLayerLockedCommand::SetLayerLockedCommand(LayerId layer, bool locked)
    : m_layer(layer)
    , m_locked(locked)
{}

bool SetLayerLockedCommand::execute(Document& document)
{
    Layer* layer = document.findLayer(m_layer);
    if (layer == nullptr || layer->isLocked() == m_locked) {
        return false;
    }
    layer->setLocked(m_locked);
    return true;
}

void SetLayerLockedCommand::undo(Document& document)
{
    if (Layer* layer = document.findLayer(m_layer)) {
        layer->setLocked(!m_locked);
    }
}

void SetLayerLockedCommand::redo(Document& document)
{
    if (Layer* layer = document.findLayer(m_layer)) {
        layer->setLocked(m_locked);
    }
}

// MoveLayerCommand

MoveLayerCommand::MoveLayerCommand(LayerId layer, std::size_t position)
    : m_layer(layer)
    , m_position(position)
{}

bool MoveLayerCommand::execute(Document& document)
{
    const std::optional<std::size_t> set_index = document.textureSetOf(m_layer);
    if (!set_index) {
        return false;
    }
    const TextureSet& set = document.textureSets().at(*set_index);
    m_previous = set.indexOf(m_layer);
    if (!document.moveLayer(m_layer, m_position)) {
        return false;
    }
    m_position = set.indexOf(m_layer); // 一番上に収めた位置
    return true;
}

void MoveLayerCommand::undo(Document& document)
{
    static_cast<void>(document.moveLayer(m_layer, m_previous));
}

void MoveLayerCommand::redo(Document& document)
{
    static_cast<void>(document.moveLayer(m_layer, m_position));
}

} // namespace ppa3d::core
