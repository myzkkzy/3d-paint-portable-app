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

/// layer_id のレイヤーを外す。無ければログに書く（履歴の使い方の誤り）
std::optional<RemovedLayer> removeOrLog(Document& document, LayerId layer_id, std::string_view what)
{
    std::optional<RemovedLayer> removed = document.removeLayer(layer_id);
    if (!removed) {
        log::error(kLogCategory,
                   "{}: layer {} not found",
                   what,
                   static_cast<std::uint32_t>(layer_id));
    }
    return removed;
}

/// source の不透明度・ブレンドモード・表示・ロックを target に写す
void copySettings(const Layer& source, Layer& target)
{
    target.setOpacity(source.opacity());
    target.setBlendMode(source.blendMode());
    target.setVisible(source.isVisible());
    target.setLocked(source.isLocked());
}

/// texture_set 番目のテクスチャセットの塗る対象を layer_id にする
void setActiveLayer(Document& document, std::size_t texture_set, LayerId layer_id)
{
    if (texture_set < document.textureSets().size()) {
        document.textureSets().at(texture_set).activeLayer = layer_id;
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
    const TextureSet& set = document.textureSets().at(m_textureSet);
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
    if (!texture_set || document.textureSets().at(*texture_set).layers.size() <= 1) {
        return false;
    }
    m_previousActive = document.textureSets().at(*texture_set).activeLayer;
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

bool canMergeDown(const Document& document, LayerId layer)
{
    const std::optional<std::size_t> texture_set = document.textureSetOf(layer);
    if (!texture_set) {
        return false;
    }
    const TextureSet& set = document.textureSets().at(*texture_set);
    const std::size_t index = set.indexOf(layer);
    if (index == 0) {
        return false; // 一番下
    }
    const Layer& upper = set.layers.at(index);
    const Layer& lower = set.layers.at(index - 1);
    // 隠したレイヤーは見えない画素を混ぜてしまう。ロックしたレイヤーの画素は変えない（ADR-063）
    return upper.isVisible() && lower.isVisible() && !upper.isLocked() && !lower.isLocked();
}

// DuplicateLayerCommand

DuplicateLayerCommand::DuplicateLayerCommand(LayerId source,
                                             std::string name,
                                             LayerReleaser releaser,
                                             LayerPixelWriter writer)
    : m_source(source)
    , m_name(std::move(name))
    , m_releaser(std::move(releaser))
    , m_writer(std::move(writer))
{}

DuplicateLayerCommand::~DuplicateLayerCommand()
{
    if (m_removed && m_releaser) {
        m_releaser(m_layer);
    }
}

bool DuplicateLayerCommand::execute(Document& document)
{
    const std::optional<std::size_t> texture_set = document.textureSetOf(m_source);
    if (!texture_set) {
        return false;
    }
    m_textureSet = *texture_set;
    const TextureSet& set = document.textureSets().at(m_textureSet);
    m_previousActive = set.activeLayer;
    const std::size_t position = set.indexOf(m_source) + 1;
    m_layer = document.addLayer(m_textureSet, m_name, position); // 塗る対象にもなる
    // addLayer で並びが変わるので、足した後に引き直す
    const Layer& source = *document.findLayer(m_source);
    Layer& copy = *document.findLayer(m_layer);
    copySettings(source, copy);
    for (const Channel channel : kChannels) {
        if (source.isAllocated(channel)) {
            copy.allocate(channel);
        }
        copy.setEnabled(channel, source.isEnabled(channel));
    }
    m_textureBytes = allocatedBytes(source, document.resolution());
    if (source.allocatedCount() > 0 && m_writer.copy) {
        m_writer.copy(m_textureSet, m_source, m_layer);
    }
    return true;
}

void DuplicateLayerCommand::undo(Document& document)
{
    m_removed = removeOrLog(document, m_layer, "Undo duplicate layer");
    setActiveLayer(document, m_textureSet, m_previousActive);
}

void DuplicateLayerCommand::redo(Document& document)
{
    restoreLayer(document, m_removed);
    setActiveLayer(document, m_textureSet, m_layer);
}

// MergeLayerDownCommand

MergeLayerDownCommand::MergeLayerDownCommand(LayerId upper,
                                             LayerReleaser releaser,
                                             LayerPixelWriter writer)
    : m_upper(upper)
    , m_releaser(std::move(releaser))
    , m_writer(std::move(writer))
{}

MergeLayerDownCommand::~MergeLayerDownCommand()
{
    if (!m_releaser) {
        return;
    }
    if (m_removedUpper && m_removedLower) {
        m_releaser(m_upper);
        m_releaser(m_lower);
    }
    if (m_removedMerged) {
        m_releaser(m_merged);
    }
}

bool MergeLayerDownCommand::execute(Document& document)
{
    if (!canMergeDown(document, m_upper)) {
        return false;
    }
    m_textureSet = *document.textureSetOf(m_upper);
    const TextureSet& set = document.textureSets().at(m_textureSet);
    m_previousActive = set.activeLayer;
    const std::size_t lower_position = set.indexOf(m_upper) - 1;
    // 外す前に写しを取っておく（外すと set の要素は無くなる）
    const Layer upper = set.layers.at(lower_position + 1);
    const Layer lower = set.layers.at(lower_position);
    m_lower = lower.id();

    m_removedUpper = document.removeLayer(m_upper);
    m_removedLower = document.removeLayer(m_lower);
    m_textureBytes = allocatedBytes(upper, document.resolution())
                     + allocatedBytes(lower, document.resolution());

    // 新しいレイヤーは下のレイヤーの名前と設定を持つ（塗る対象にもなる）
    m_merged = document.addLayer(m_textureSet, lower.name(), lower_position);
    Layer& merged = *document.findLayer(m_merged);
    copySettings(lower, merged);
    // どちらかが確保しているチャンネルを、すべて結合する（ADR-069）。有効／無効は、下のレイヤーが
    // 確保していれば下に、上だけが確保していれば上に合わせる
    bool painted = false;
    for (const Channel channel : kChannels) {
        if (!upper.isAllocated(channel) && !lower.isAllocated(channel)) {
            continue;
        }
        painted = true;
        merged.allocate(channel);
        const Layer& owner = lower.isAllocated(channel) ? lower : upper;
        merged.setEnabled(channel, owner.isEnabled(channel));
    }
    if (painted) {
        if (m_writer.merge) {
            m_writer.merge(LayerMerge{.textureSet = m_textureSet,
                                      .lower = m_lower,
                                      .upper = m_upper,
                                      .target = m_merged,
                                      .upperOpacity = upper.opacity(),
                                      .upperBlendMode = upper.blendMode()});
        }
    }
    return true;
}

void MergeLayerDownCommand::undo(Document& document)
{
    m_removedMerged = removeOrLog(document, m_merged, "Undo merge down");
    // 外した逆の順（下を先）に戻すと、どちらも元の位置になる
    restoreLayer(document, m_removedLower);
    restoreLayer(document, m_removedUpper);
    setActiveLayer(document, m_textureSet, m_previousActive);
}

void MergeLayerDownCommand::redo(Document& document)
{
    m_removedUpper = removeOrLog(document, m_upper, "Redo merge down");
    m_removedLower = removeOrLog(document, m_lower, "Redo merge down");
    restoreLayer(document, m_removedMerged);
    setActiveLayer(document, m_textureSet, m_merged);
}

} // namespace ppa3d::core
