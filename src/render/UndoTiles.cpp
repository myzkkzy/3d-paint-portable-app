#include "render/UndoTiles.h"

#include "core/Channel.h"
#include "core/Log.h"
#include "core/StrokeTiles.h"
#include "rhi/CommandList.h"
#include "rhi/Device.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace ppa3d::render {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "render";

/// バッファの中身のバイト数の合計（前と後）
std::size_t entryBytes(std::span<const rhi::BufferTextureRegion> regions,
                       std::uint32_t texel_bytes) noexcept
{
    std::size_t bytes = 0;
    for (const rhi::BufferTextureRegion& region : regions) {
        bytes += std::size_t{region.rect.extent.width} * region.rect.extent.height * texel_bytes;
    }
    return bytes * 2;
}

} // namespace

UndoTiles::~UndoTiles()
{
    clear();
}

void UndoTiles::beginFrame()
{
    ++m_frame;
    for (auto it = m_entries.begin(); it != m_entries.end();) {
        if (it->second.released && it->second.lastUse + rhi::kFramesInFlight <= m_frame) {
            destroyEntry(it->second);
            it = m_entries.erase(it);
        } else {
            ++it;
        }
    }
}

std::optional<std::size_t> UndoTiles::recordBefore(rhi::CommandList& commands,
                                                   std::size_t texture_set,
                                                   core::LayerId layer,
                                                   core::Channel channel,
                                                   rhi::TextureHandle layer_texture,
                                                   std::uint32_t texture_size,
                                                   std::span<const std::uint32_t> tiles)
{
    const std::uint32_t texel_bytes = core::bytesPerTexel(core::channelFormat(channel));
    TileSet set{.textureSet = texture_set,
                .layer = layer,
                .channel = channel,
                .regions = {},
                .before = {},
                .after = {}};
    std::uint64_t offset = 0;
    for (const std::uint32_t tile : tiles) {
        const core::TileRect rect = core::tileRect(tile, texture_size);
        if (rect.width == 0 || rect.height == 0) {
            continue;
        }
        const rhi::Rect2D area{.x = static_cast<std::int32_t>(rect.x),
                               .y = static_cast<std::int32_t>(rect.y),
                               .extent = rhi::Extent2D{.width = rect.width, .height = rect.height}};
        set.regions.push_back(rhi::BufferTextureRegion{.bufferOffset = offset, .rect = area});
        offset += std::uint64_t{rect.width} * rect.height * texel_bytes;
    }
    if (offset == 0 || !layer_texture.valid()) {
        return std::nullopt;
    }
    set.before = m_device->createBuffer(rhi::BufferDesc{.size = offset,
                                                        .usage = rhi::BufferUsage::TransferSource,
                                                        .memory = rhi::MemoryUsage::HostStorage,
                                                        .name = "Undo tiles before"});
    set.after = m_device->createBuffer(rhi::BufferDesc{.size = offset,
                                                       .usage = rhi::BufferUsage::TransferSource,
                                                       .memory = rhi::MemoryUsage::HostStorage,
                                                       .name = "Undo tiles after"});
    if (!set.before.valid() || !set.after.valid()) {
        // メモリが足りない。このストロークは取り消せないが、塗るのは続ける
        log::error(kLogCategory,
                   "Cannot keep {} tiles ({} bytes) for undo",
                   set.regions.size(),
                   offset * 2);
        m_device->destroyBuffer(set.before);
        m_device->destroyBuffer(set.after);
        return std::nullopt;
    }
    commands.copyTextureToBuffer(layer_texture, set.before, set.regions);
    m_open.push_back(std::move(set));
    return m_open.size() - 1;
}

void UndoTiles::recordAfter(rhi::CommandList& commands, std::size_t slot, rhi::TextureHandle source)
{
    if (slot >= m_open.size()) {
        return;
    }
    const TileSet& set = m_open.at(slot);
    commands.copyTextureToBuffer(source, set.after, set.regions);
}

void UndoTiles::finishStroke()
{
    if (m_open.empty()) {
        return;
    }
    const std::uint64_t stroke = m_nextId++;
    m_entries.emplace(stroke,
                      Entry{.sets = std::exchange(m_open, {}),
                            .lastUse = m_frame,
                            .released = false});
    m_finished.push_back(stroke);
}

std::vector<std::unique_ptr<core::PixelChange>> UndoTiles::takeChanges()
{
    std::vector<std::unique_ptr<core::PixelChange>> changes;
    for (const std::uint64_t stroke : std::exchange(m_finished, {})) {
        const auto found = m_entries.find(stroke);
        if (found == m_entries.end()) {
            continue; // clear で消えた
        }
        std::size_t bytes = 0;
        for (const TileSet& set : found->second.sets) {
            bytes += entryBytes(set.regions, core::bytesPerTexel(core::channelFormat(set.channel)));
        }
        changes.push_back(std::make_unique<TilePixelChange>(m_self, stroke, bytes));
    }
    return changes;
}

void UndoTiles::requestApply(std::uint64_t stroke, bool after)
{
    m_requests.push_back(Request{.id = stroke, .after = after});
}

void UndoTiles::recordRequests(rhi::CommandList& commands,
                               const LayerTextureLookup& layer_texture,
                               const MarkDirty& mark_dirty,
                               std::optional<std::size_t> max_count)
{
    const std::size_t count = std::min(max_count.value_or(m_requests.size()), m_requests.size());
    std::vector<Request> requests(m_requests.begin(),
                                  std::next(m_requests.begin(), static_cast<std::ptrdiff_t>(count)));
    m_requests.erase(m_requests.begin(),
                     std::next(m_requests.begin(), static_cast<std::ptrdiff_t>(count)));
    for (const Request& request : requests) {
        const auto found = m_entries.find(request.id);
        if (found == m_entries.end() || found->second.released) {
            continue; // 履歴から捨てた・clear で消えた
        }
        Entry& entry = found->second;
        for (const TileSet& set : entry.sets) {
            const rhi::TextureHandle texture = layer_texture(set.layer, set.channel);
            if (!texture.valid()) {
                log::error(kLogCategory,
                           "Undo: the texture of layer {} is missing",
                           static_cast<std::uint32_t>(set.layer));
                continue;
            }
            commands.copyBufferToTexture(request.after ? set.after : set.before,
                                         texture,
                                         set.regions);
            mark_dirty(set.textureSet, set.layer);
        }
        touch(entry);
    }
}

void UndoTiles::release(std::uint64_t stroke) noexcept
{
    const auto found = m_entries.find(stroke);
    if (found == m_entries.end()) {
        return;
    }
    if (found->second.lastUse + rhi::kFramesInFlight <= m_frame) {
        destroyEntry(found->second);
        m_entries.erase(found);
    } else {
        found->second.released = true; // GPU が使い終わってから beginFrame で壊す
    }
}

void UndoTiles::clear() noexcept
{
    for (const auto& [stroke, entry] : m_entries) {
        destroyEntry(entry);
    }
    m_entries.clear();
    destroyEntry(Entry{.sets = std::exchange(m_open, {}), .lastUse = 0, .released = false});
    m_finished.clear();
    m_requests.clear();
}

void UndoTiles::destroyEntry(const Entry& entry) noexcept
{
    for (const TileSet& set : entry.sets) {
        m_device->destroyBuffer(set.before);
        m_device->destroyBuffer(set.after);
    }
}

TilePixelChange::~TilePixelChange()
{
    if (const std::shared_ptr<UndoTiles> tiles = m_tiles.lock()) {
        tiles->release(m_id);
    }
}

void TilePixelChange::undo()
{
    if (const std::shared_ptr<UndoTiles> tiles = m_tiles.lock()) {
        tiles->requestApply(m_id, false);
    }
}

void TilePixelChange::redo()
{
    if (const std::shared_ptr<UndoTiles> tiles = m_tiles.lock()) {
        tiles->requestApply(m_id, true);
    }
}

} // namespace ppa3d::render
