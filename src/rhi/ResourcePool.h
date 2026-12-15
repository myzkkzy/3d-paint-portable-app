#pragma once

// ハンドルとリソースの対応表（#36、ADR-030）。バックエンドがリソースの種類ごとに 1 つ持つ
//   空いた番号は使い回し、そのたびに世代を 1 つ進める（古いハンドルは get で見つからない）。

#include "rhi/Handle.h"

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace ppa3d::rhi {

template<class T, class Tag>
class ResourcePool
{
public:
    using HandleType = Handle<Tag>;

    /// value を入れ、そのハンドルを返す
    [[nodiscard]] HandleType insert(T value)
    {
        std::uint32_t index = 0;
        if (!m_free.empty()) {
            index = m_free.back();
            m_free.pop_back();
        } else {
            index = static_cast<std::uint32_t>(m_slots.size());
            m_slots.emplace_back();
        }
        Slot& slot = m_slots.at(index);
        slot.value.emplace(std::move(value));
        return HandleType{.index = index, .generation = slot.generation};
    }

    /// handle が指すリソース。無い・破棄済み・古いハンドルなら nullptr
    [[nodiscard]] T* get(HandleType handle) noexcept
    {
        Slot* slot = find(handle);
        return slot != nullptr ? &*slot->value : nullptr;
    }

    [[nodiscard]] const T* get(HandleType handle) const noexcept
    {
        const Slot* slot = find(handle);
        return slot != nullptr ? &*slot->value : nullptr;
    }

    /// handle のリソースを破棄する。無い・古いハンドルなら false（何もしない）
    bool remove(HandleType handle)
    {
        Slot* slot = find(handle);
        if (slot == nullptr) {
            return false;
        }
        slot->value.reset();
        // 0 は無効の印なので飛ばす
        slot->generation = slot->generation + 1 == 0 ? 1 : slot->generation + 1;
        m_free.push_back(handle.index);
        return true;
    }

    /// すべて破棄する（破棄の順序を決めたいときに、持ち主のデストラクタから呼ぶ）
    void clear()
    {
        m_slots.clear();
        m_free.clear();
    }

    /// 生きているリソースの数
    [[nodiscard]] std::size_t size() const noexcept { return m_slots.size() - m_free.size(); }

private:
    struct Slot
    {
        std::optional<T> value;
        std::uint32_t generation = 1;
    };

    [[nodiscard]] Slot* find(HandleType handle) noexcept
    {
        if (!handle.valid() || handle.index >= m_slots.size()) {
            return nullptr;
        }
        Slot& slot = m_slots.at(handle.index);
        return slot.value && slot.generation == handle.generation ? &slot : nullptr;
    }

    [[nodiscard]] const Slot* find(HandleType handle) const noexcept
    {
        if (!handle.valid() || handle.index >= m_slots.size()) {
            return nullptr;
        }
        const Slot& slot = m_slots.at(handle.index);
        return slot.value && slot.generation == handle.generation ? &slot : nullptr;
    }

    std::vector<Slot> m_slots;
    std::vector<std::uint32_t> m_free;
};

} // namespace ppa3d::rhi
