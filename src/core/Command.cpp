#include "core/Command.h"

#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <utility>

namespace ppa3d::core {

bool CommandHistory::execute(std::unique_ptr<Command> command, Document& document)
{
    if (!command || !command->execute(document)) {
        return false;
    }
    push(std::move(command));
    return true;
}

void CommandHistory::push(std::unique_ptr<Command> command)
{
    if (!command) {
        return;
    }
    dropRedo();
    m_commands.push_back(std::move(command));
    ++m_position;
    ++m_revision;
    trimToLimit();
}

void CommandHistory::setMemoryLimit(std::size_t bytes)
{
    m_memoryLimit = bytes;
    trimToLimit();
}

void CommandHistory::trimToLimit()
{
    std::size_t bytes = memoryBytes();
    std::size_t drop = 0;
    // 実行済みの古いものから捨てる。最後に入れたもの（実行済みの最後）は残す
    while (bytes > m_memoryLimit && drop + 1 < m_position) {
        bytes -= m_commands.at(drop)->memoryBytes();
        ++drop;
    }
    dropOldest(drop);
}

std::size_t CommandHistory::releaseMemory(std::size_t bytes)
{
    std::size_t freed = 0;
    // やり直しの履歴は、新しいものから捨てる
    while (freed < bytes && canRedo()) {
        freed += m_commands.back()->memoryBytes();
        m_commands.pop_back();
        ++m_droppedCount;
    }
    // 保存済みの状態が捨てた側にあれば、もう戻れない
    if (m_cleanPosition && *m_cleanPosition > m_commands.size()) {
        m_cleanPosition.reset();
    }
    std::size_t drop = 0;
    while (freed < bytes && drop < m_position) {
        freed += m_commands.at(drop)->memoryBytes();
        ++drop;
    }
    dropOldest(drop);
    return freed;
}

void CommandHistory::dropOldest(std::size_t count)
{
    if (count == 0) {
        return;
    }
    m_commands.erase(m_commands.begin(),
                     std::next(m_commands.begin(), static_cast<std::ptrdiff_t>(count)));
    m_position -= count;
    m_droppedCount += count;
    // 保存済みの状態が捨てた側にあれば、もう戻れない
    if (m_cleanPosition) {
        m_cleanPosition = *m_cleanPosition >= count ? std::optional(*m_cleanPosition - count)
                                                    : std::nullopt;
    }
}

bool CommandHistory::undo(Document& document)
{
    if (!canUndo()) {
        return false;
    }
    --m_position;
    m_commands.at(m_position)->undo(document);
    ++m_revision;
    return true;
}

bool CommandHistory::redo(Document& document)
{
    if (!canRedo()) {
        return false;
    }
    m_commands.at(m_position)->redo(document);
    ++m_position;
    ++m_revision;
    return true;
}

const Command* CommandHistory::nextUndo() const noexcept
{
    return canUndo() ? m_commands.at(m_position - 1).get() : nullptr;
}

const Command* CommandHistory::nextRedo() const noexcept
{
    return canRedo() ? m_commands.at(m_position).get() : nullptr;
}

void CommandHistory::clear() noexcept
{
    m_commands.clear();
    m_position = 0;
    m_cleanPosition = 0;
    ++m_revision;
}

std::size_t CommandHistory::memoryBytes() const noexcept
{
    std::size_t bytes = 0;
    for (const auto& command : m_commands) {
        bytes += command->memoryBytes();
    }
    return bytes;
}

void CommandHistory::dropRedo() noexcept
{
    m_commands.erase(std::next(m_commands.begin(), static_cast<std::ptrdiff_t>(m_position)),
                     m_commands.end());
    // 保存済みの状態が捨てた側にあれば、もう戻れない
    if (m_cleanPosition && *m_cleanPosition > m_position) {
        m_cleanPosition.reset();
    }
}

} // namespace ppa3d::core
