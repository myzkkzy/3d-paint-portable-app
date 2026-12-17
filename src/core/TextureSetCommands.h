#pragma once

// テクスチャセットの設定のコマンド（#108、ADR-074）
//   高さから作る法線の強さを、Undo の履歴に入れる操作にする。テクスチャセットは番号で指す
//   （テクスチャセットはモデルのマテリアルの数だけあり、ドキュメントの中で増減しない）

#include "core/Command.h"

#include <cstddef>

namespace ppa3d::core {

/// テクスチャセットの、高さから作る法線の強さを変える
class SetHeightStrengthCommand final : public Command
{
public:
    SetHeightStrengthCommand(std::size_t texture_set, float strength);

    [[nodiscard]] CommandType type() const noexcept override { return CommandType::HeightStrength; }

    /// テクスチャセットが無い・値が変わらなければ false。値は clampHeightStrength で収める
    [[nodiscard]] bool execute(Document& document) override;
    void undo(Document& document) override;
    void redo(Document& document) override;

private:
    std::size_t m_textureSet;
    float m_strength;
    float m_previous = 0.0F;
};

} // namespace ppa3d::core
